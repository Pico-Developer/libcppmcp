// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/Transport/PocoClientTransport.h"

#include "private/common/MCPHttpHeaders.h"
#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

#include <Poco/Exception.h>
#include <Poco/Net/Context.h>
#include <Poco/Net/HTTPClientSession.h>
#include <Poco/Net/HTTPRequest.h>
#include <Poco/Net/HTTPResponse.h>
#include <Poco/Net/HTTPSClientSession.h>
#include <Poco/URI.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <ostream>
#include <sstream>
#include <streambuf>
#include <utility>

namespace CppMcpClient {

class PocoClientTransport::HeaderSchemaCache {
 public:
  void replace(
      std::map<std::string, std::vector<CppMcp::McpHeaderParamSpec>> specs) {
    std::lock_guard<std::mutex> lock(mutex_);
    tool_header_specs_ = std::move(specs);
  }

  std::vector<CppMcp::McpHeaderParamSpec> find(const std::string &name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tool_header_specs_.find(name);
    return it == tool_header_specs_.end()
               ? std::vector<CppMcp::McpHeaderParamSpec>{}
               : it->second;
  }

 private:
  mutable std::mutex mutex_;
  std::map<std::string, std::vector<CppMcp::McpHeaderParamSpec>>
      tool_header_specs_;
};

static bool parseJson(const std::string &s, jsoncons::json &out) {
  std::optional<jsoncons::json> parsed = CppMcp::parseJson(s);
  if (!parsed) {
    return false;
  }
  out = *parsed;
  return true;
}

static bool readBounded(std::istream &input, std::size_t max_bytes,
                        std::string &output) {
  output.clear();
  char buffer[8192];
  while (input.good()) {
    input.read(buffer, sizeof(buffer));
    const std::streamsize count = input.gcount();
    if (count <= 0) {
      break;
    }
    const std::size_t chunk_size = static_cast<std::size_t>(count);
    if (chunk_size > max_bytes - output.size()) {
      output.clear();
      return false;
    }
    output.append(buffer, chunk_size);
  }
  return true;
}

PocoClientTransport::PocoClientTransport(std::string server_url,
                                         std::string protocol_version)
    : server_url_(std::move(server_url)),
      header_schema_cache_(std::make_unique<HeaderSchemaCache>()) {
  protocol_version_ = protocol_version.empty()
                          ? std::string(CppMcp::kDefaultMcpProtocolVersion)
                          : std::move(protocol_version);
}

PocoClientTransport::~PocoClientTransport() { stop(); }

bool PocoClientTransport::start() {
  // No-op: the stateless Streamable HTTP transport has no standing connection.
  // Each sendMessage() performs a single POST.
  (void)createSession();
  stopping_.store(false);
  {
    std::lock_guard<std::mutex> lock(session_mu_);
    cancelled_requests_.clear();
  }
  return true;
}

void PocoClientTransport::stop() {
  stopping_.store(true);
  std::vector<std::shared_ptr<Poco::Net::HTTPClientSession>> sessions;
  {
    std::lock_guard<std::mutex> lock(session_mu_);
    sessions = active_sessions_;
  }
  for (const auto &session : sessions) {
    if (!session) {
      continue;
    }
    try {
      session->abort();
    } catch (...) {
    }
  }
}

bool PocoClientTransport::cancelRequest(const CppMcp::RequestId &request_id) {
  const std::string id_key =
      CppMcp::jsonRpcIdToKey(CppMcp::requestIdToJson(request_id));
  std::shared_ptr<Poco::Net::HTTPClientSession> session;
  {
    std::lock_guard<std::mutex> lock(session_mu_);
    cancelled_requests_.insert(id_key);
    auto it = sessions_by_id_.find(id_key);
    if (it != sessions_by_id_.end()) {
      session = it->second;
    }
  }
  if (session) {
    try {
      session->abort();
    } catch (...) {
    }
  }
  // Streamable HTTP cancellation is transport-native: closing the request's
  // response stream is the signal, and notifications/cancelled must not be
  // posted. Returning true also covers cancellation before sendMessage()
  // registers a session; the recorded id makes that pending send fail.
  return true;
}

void PocoClientTransport::updateToolDefinitions(
    const std::vector<CppMcp::ToolDefinition> &tools) {
  std::map<std::string, std::vector<CppMcp::McpHeaderParamSpec>> next;
  for (const CppMcp::ToolDefinition &tool : tools) {
    const std::optional<jsoncons::json> schema =
        CppMcp::jsonObjToJson(tool.inputSchema_jsonObj);
    if (!schema.has_value()) {
      continue;
    }
    std::vector<CppMcp::McpHeaderParamSpec> specs =
        CppMcp::collectMcpHeaderParamSpecs(*schema);
    if (!specs.empty()) {
      next[tool.name] = std::move(specs);
    }
  }
  header_schema_cache_->replace(std::move(next));
}

bool PocoClientTransport::dispatchSseEvent(
    std::string &event_type, std::vector<std::string> &data_lines,
    std::size_t &event_bytes,
    const std::optional<CppMcp::RequestId> &request_id) {
  bool valid = true;
  if ((event_type.empty() || event_type == "message") && !data_lines.empty()) {
    std::ostringstream oss;
    for (size_t i = 0; i < data_lines.size(); ++i) {
      if (i) {
        oss << "\n";
      }
      oss << data_lines[i];
    }
    const std::string serialized = oss.str();
    jsoncons::json parsed;
    if (parseJson(serialized, parsed) && parsed.is_object()) {
      dispatchMessage(serialized, request_id);
    } else {
      valid = false;
    }
  }
  event_type.clear();
  data_lines.clear();
  event_bytes = 0;
  return valid;
}

bool PocoClientTransport::consumeSseBody(
    std::istream &rs, const std::optional<CppMcp::RequestId> &request_id) {
  // Minimal SSE parsing: dispatch each `message` event's JSON payload to the
  // handler. There is no resumability, so event ids are ignored.
  std::string event_type;
  std::vector<std::string> data_lines;
  std::size_t event_bytes = 0;
  std::string line;
  while (!stopping_.load() && std::getline(rs, line)) {
    if (line.size() > CppMcp::kMcpMaxMessageBytes) {
      return false;
    }
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }

    if (line.rfind("event:", 0) == 0) {
      event_type = line.substr(std::string("event:").size());
      while (!event_type.empty() && event_type.front() == ' ') {
        event_type.erase(event_type.begin());
      }
      continue;
    }
    if (line.rfind("data:", 0) == 0) {
      std::string d = line.substr(std::string("data:").size());
      while (!d.empty() && d.front() == ' ') {
        d.erase(d.begin());
      }
      const std::size_t separator_bytes = data_lines.empty() ? 0 : 1;
      if (separator_bytes > CppMcp::kMcpMaxMessageBytes - event_bytes ||
          d.size() >
              CppMcp::kMcpMaxMessageBytes - event_bytes - separator_bytes) {
        return false;
      }
      event_bytes += separator_bytes + d.size();
      data_lines.push_back(std::move(d));
      continue;
    }
    if (line.rfind("id:", 0) == 0) {
      continue;  // event ids are informational only in the stateless model
    }
    if (line.empty()) {
      if (!dispatchSseEvent(event_type, data_lines, event_bytes, request_id)) {
        return false;
      }
    }
  }
  // A server MAY terminate the stream on the final response without a trailing
  // blank line; flush any buffered event so the final JSON-RPC response is not
  // lost. See basic/transports/streamable-http (Receiving Messages).
  return dispatchSseEvent(event_type, data_lines, event_bytes, request_id);
}

Transport::SendResult PocoClientTransport::sendMessage(
    std::string_view message_jsonObj) {
  if (stopping_.load()) {
    return SendResult::Failed;
  }
  const std::string body(message_jsonObj);
  const std::optional<jsoncons::json> parsed_message = CppMcp::parseJson(body);
  if (!parsed_message.has_value() || !parsed_message->is_object()) {
    return SendResult::Failed;
  }
  const jsoncons::json &wire_message = *parsed_message;
  const std::string id_key =
      wire_message.contains(CppMcp::kKeyId)
          ? CppMcp::jsonRpcIdToKey(wire_message[CppMcp::kKeyId])
          : std::string();
  const std::optional<CppMcp::RequestId> request_id =
      id_key.empty() ? std::nullopt
                     : CppMcp::requestIdFromJson(wire_message[CppMcp::kKeyId]);
  if (!id_key.empty() && !request_id.has_value()) {
    return SendResult::Failed;
  }

  Poco::URI uri(server_url_);
  std::string path = uri.getPathAndQuery();
  if (path.empty()) {
    path = "/";
  }

  std::shared_ptr<Poco::Net::HTTPClientSession> session = createSession();
  // Bound connection establishment and writes. Id-bearing requests are
  // interrupted by MCPClient's logical timeout, so do not apply a receive-idle
  // timeout that would incorrectly terminate an acknowledged, quiet
  // subscriptions/listen stream. Fire-and-forget notifications have no
  // RequestTracker entry, so retain a bounded receive wait for their HTTP ack.
  session->setConnectTimeout(
      Poco::Timespan(CppMcp::kClientHttpConnectTimeoutSeconds, 0));
  session->setSendTimeout(
      Poco::Timespan(CppMcp::kClientHttpSendTimeoutSeconds, 0));
  if (id_key.empty()) {
    session->setReceiveTimeout(Poco::Timespan(
        CppMcp::kClientHttpNotificationReceiveTimeoutSeconds, 0));
  } else {
    session->setReceiveTimeout(Poco::Timespan(0));
  }
  {
    std::lock_guard<std::mutex> lock(session_mu_);
    if (stopping_.load()) {
      return SendResult::Failed;
    }
    if (!id_key.empty()) {
      auto cancelled = cancelled_requests_.find(id_key);
      if (cancelled != cancelled_requests_.end()) {
        cancelled_requests_.erase(cancelled);
        return SendResult::Failed;
      }
    }
    active_sessions_.push_back(session);
    if (!id_key.empty()) {
      sessions_by_id_[id_key] = session;
    }
  }
  struct SessionCleanup {
    PocoClientTransport *self;
    std::string id_key;
    std::shared_ptr<Poco::Net::HTTPClientSession> session;
    ~SessionCleanup() { self->removeActiveSession(id_key, session); }
  } cleanup{this, id_key, session};

  try {
    Poco::Net::HTTPRequest req(Poco::Net::HTTPRequest::HTTP_POST, path,
                               Poco::Net::HTTPMessage::HTTP_1_1);
    req.setContentType(CppMcp::kMimeApplicationJson);
    // POST Accept lists both JSON and SSE; the server may answer with either.
    req.set(CppMcp::kHeaderAccept, "application/json, text/event-stream");
    // SEP-2243 routing header mirrors the per-request `_meta` protocol version.
    req.set(CppMcp::kHeaderMcpProtocolVersion,
            CppMcp::mcpMessageProtocolVersion(wire_message, protocol_version_));
    if (wire_message.contains(CppMcp::kKeyMethod) &&
        wire_message[CppMcp::kKeyMethod].is_string()) {
      req.set(CppMcp::kHeaderMcpMethod,
              CppMcp::encodeMcpRoutingHeaderValue(
                  wire_message[CppMcp::kKeyMethod].as<std::string>()));
    }
    const std::string routing_name =
        CppMcp::mcpMessageRoutingName(wire_message);
    if (!routing_name.empty()) {
      req.set(CppMcp::kHeaderMcpName,
              CppMcp::encodeMcpRoutingHeaderValue(routing_name));
    }

    if (wire_message.get_value_or<std::string>(CppMcp::kKeyMethod,
                                               std::string()) ==
            CppMcp::toString(CppMcp::MethodNames::ToolsCall) &&
        !routing_name.empty()) {
      const std::vector<CppMcp::McpHeaderParamSpec> specs =
          header_schema_cache_->find(routing_name);
      if (!specs.empty()) {
        const jsoncons::json arguments =
            CppMcp::mcpMessageArguments(wire_message);
        for (const CppMcp::McpHeaderParamSpec &spec : specs) {
          const jsoncons::json *value =
              CppMcp::findJsonAtPath(arguments, spec.path);
          if (!value) {
            continue;
          }
          const std::optional<std::string> header_value =
              CppMcp::jsonPrimitiveToMcpHeaderString(*value);
          if (!header_value.has_value()) {
            continue;
          }
          req.set(std::string(CppMcp::kHeaderMcpParamPrefix) + spec.header_name,
                  CppMcp::encodeMcpRoutingHeaderValue(*header_value));
        }
      }
    }
    req.setContentLength(static_cast<int>(body.size()));

    std::ostream &os = session->sendRequest(req);
    os << body;

    Poco::Net::HTTPResponse resp;
    std::istream &rs = session->receiveResponse(resp);
    const std::string content_type = resp.getContentType();
    if (resp.hasContentLength() &&
        resp.getContentLength64() >
            static_cast<Poco::Int64>(CppMcp::kMcpMaxMessageBytes)) {
      return SendResult::Failed;
    }
    if (resp.getStatus() < 200 || resp.getStatus() >= 300) {
      std::string error_body;
      if (!readBounded(rs, CppMcp::kMcpMaxMessageBytes, error_body)) {
        return SendResult::Failed;
      }
      jsoncons::json parsed;
      if (parseJson(error_body, parsed) && parsed.is_object()) {
        dispatchMessage(error_body, request_id);
        return SendResult::Accepted;
      }
      return SendResult::Failed;
    }

    if (content_type.find(CppMcp::kMimeTextEventStream) != std::string::npos) {
      return consumeSseBody(rs, request_id) ? SendResult::StreamClosed
                                            : SendResult::Failed;
    }
    if (content_type.find(CppMcp::kMimeApplicationJson) == std::string::npos) {
      return wire_message.contains(CppMcp::kKeyId) ? SendResult::Failed
                                                   : SendResult::Accepted;
    }

    std::string body_str;
    if (!readBounded(rs, CppMcp::kMcpMaxMessageBytes, body_str)) {
      return SendResult::Failed;
    }
    if (!body_str.empty()) {
      jsoncons::json parsed;
      if (parseJson(body_str, parsed) && parsed.is_object()) {
        dispatchMessage(body_str, request_id);
      } else {
        return SendResult::Failed;
      }
    } else if (wire_message.contains(CppMcp::kKeyId)) {
      return SendResult::Failed;
    }
    return SendResult::Accepted;
  } catch (const Poco::Exception &) {
    return SendResult::Failed;
  } catch (...) {
    return SendResult::Failed;
  }
}

std::shared_ptr<Poco::Net::HTTPClientSession>
PocoClientTransport::createSession() const {
  Poco::URI uri(server_url_);
  const std::string &scheme = uri.getScheme();
  const std::string &host = uri.getHost();
  if (host.empty()) {
    throw Poco::InvalidArgumentException("MCP server URL has no host");
  }
  if (scheme == "http") {
    const unsigned short port =
        uri.getPort() != 0 ? static_cast<std::uint16_t>(uri.getPort()) : 80;
    return std::make_shared<Poco::Net::HTTPClientSession>(host, port);
  }
  if (scheme == "https") {
    const unsigned short port =
        uri.getPort() != 0 ? static_cast<std::uint16_t>(uri.getPort()) : 443;
    Poco::Net::Context::Ptr context =
        new Poco::Net::Context(Poco::Net::Context::CLIENT_USE, "", "", "",
                               Poco::Net::Context::VERIFY_STRICT, 9, true,
                               "ALL:!ADH:!LOW:!EXP:!MD5:@STRENGTH");
    return std::make_shared<Poco::Net::HTTPSClientSession>(host, port, context);
  }
  throw Poco::InvalidArgumentException("MCP server URL must use http or https");
}

void PocoClientTransport::removeActiveSession(
    const std::string &id_key,
    const std::shared_ptr<Poco::Net::HTTPClientSession> &session) {
  std::lock_guard<std::mutex> lock(session_mu_);
  active_sessions_.erase(
      std::remove(active_sessions_.begin(), active_sessions_.end(), session),
      active_sessions_.end());
  if (!id_key.empty()) {
    cancelled_requests_.erase(id_key);
    auto it = sessions_by_id_.find(id_key);
    if (it != sessions_by_id_.end() && it->second == session) {
      sessions_by_id_.erase(it);
    }
  }
}

}  // namespace CppMcpClient
