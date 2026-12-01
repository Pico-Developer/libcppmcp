// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/PocoTransport.h"

#include "private/common/MCPHttpHeaders.h"
#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/ToolsHandler.h"
#include "private/server/Logger.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/ServerRuntime.h"
#include "private/server/Transport/MCPOAuthInternal.h"
#include "private/server/Transport/McpWireProtocol.h"
#include "private/server/Transport/OriginPolicy.h"
#include "private/server/Transport/ProtocolVersionPolicy.h"
#include "private/server/Transport/SseStreamManager.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/Rpc/Tool.h"
#include "server/Transport/MCPOAuth.h"

#include <Poco/Net/HTTPRequestHandler.h>
#include <Poco/Net/HTTPRequestHandlerFactory.h>
#include <Poco/Net/HTTPServer.h>
#include <Poco/Net/HTTPServerParams.h>
#include <Poco/Net/HTTPServerRequest.h>
#include <Poco/Net/HTTPServerResponse.h>
#include <Poco/Net/ServerSocket.h>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace CppMcpServer {

static size_t approximateHeaderBytes(
    const Poco::Net::HTTPServerRequest &request) {
  size_t total = 0;
  for (auto it = request.begin(); it != request.end(); ++it) {
    total += it->first.size();
    total += it->second.size();
    total += 4;  // ": " + "\r\n"
  }
  return total;
}

static std::map<std::string, std::string> snapshotHeaders(
    const Poco::Net::HTTPServerRequest &request) {
  std::map<std::string, std::string> headers;
  for (auto it = request.begin(); it != request.end(); ++it) {
    headers[CppMcp::asciiLower(it->first)] = it->second;
  }
  return headers;
}

static CppMcpServer::AuthContext makeHttpAuthContext(
    const Poco::Net::HTTPServerRequest &request,
    const std::string &protocol_version, const std::string &path,
    size_t body_size, const jsoncons::json &payload) {
  CppMcpServer::AuthContext context;
  context.transport = "http";
  context.protocol_version = protocol_version;
  context.http_method = request.getMethod();
  context.uri = request.getURI();
  context.path = path;
  context.remote_address = request.clientAddress().toString();
  context.headers = snapshotHeaders(request);
  context.body_size = body_size;
  context.payload_jsonval = CppMcp::jsonValFromJson(payload);
  if (payload.is_object()) {
    context.json_rpc_method =
        payload.get_value_or<std::string>(CppMcp::kKeyMethod, std::string(""));
    const jsoncons::json *id = CppMcp::findMember(payload, CppMcp::kKeyId);
    if (id != nullptr) {
      context.json_rpc_id = CppMcp::requestIdFromJson(*id);
    }
    context.is_notification = payload.contains(CppMcp::kKeyMethod) &&
                              !payload.contains(CppMcp::kKeyId);
  }
  return context;
}

static bool isSafeHttpHeaderValue(const std::string &value) {
  for (char character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if ((byte < 0x20 && byte != '\t') || byte == 0x7f) {
      return false;
    }
  }
  return true;
}

std::optional<jsoncons::json> parseObject(
    const std::string &serialized_jsonObj) {
  return CppMcp::jsonObjToJson(serialized_jsonObj);
}

std::optional<jsoncons::json> parseOptionalObject(
    const std::optional<std::string> &serialized) {
  if (!serialized.has_value()) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed = CppMcp::parseJson(*serialized);
  return parsed.has_value() && parsed->is_object() ? parsed : std::nullopt;
}

static void sendEmptyHttpStatus(Poco::Net::HTTPServerResponse &response,
                                int status, const std::string &reason = {},
                                const std::string &www_authenticate = {}) {
  response.setStatus(static_cast<Poco::Net::HTTPResponse::HTTPStatus>(status));
  if (!reason.empty() && isSafeHttpHeaderValue(reason)) {
    response.setReason(reason);
  }
  if (!www_authenticate.empty() && isSafeHttpHeaderValue(www_authenticate)) {
    response.set("WWW-Authenticate", www_authenticate);
  }
  response.set(CppMcp::kHeaderAcceptPost, CppMcp::kAcceptPostValue);
  response.setContentLength(0);
  (void)response.send();
}

static void sendJsonResponse(Poco::Net::HTTPServerResponse &response,
                             Poco::Net::HTTPResponse::HTTPStatus status,
                             const jsoncons::json &body) {
  const std::string payload = CppMcp::dumpCompact(body);
  response.setStatus(status);
  response.setContentType(CppMcp::kMimeApplicationJsonUtf8);
  response.set(CppMcp::kHeaderAcceptPost, CppMcp::kAcceptPostValue);
  response.setContentLength(static_cast<int>(payload.size()));
  std::ostream &out = response.send();
  out << payload;
}

// Maps a dispatched JSON-RPC response to the HTTP status SEP-2243 requires.
// Success and in-band tool errors are 200; protocol-level MCP errors carry
// dedicated status codes so intermediaries can act on the status line without
// parsing the body.
static Poco::Net::HTTPResponse::HTTPStatus httpStatusForResponse(
    const jsoncons::json &resp, const jsoncons::json *request = nullptr) {
  if (!resp.is_object() || !resp.contains(CppMcp::kKeyError) ||
      !resp[CppMcp::kKeyError].is_object()) {
    return Poco::Net::HTTPResponse::HTTP_OK;
  }
  const jsoncons::json &error = resp[CppMcp::kKeyError];
  if (!error.contains(CppMcp::kKeyCode) ||
      !(error[CppMcp::kKeyCode].is_int64() ||
        error[CppMcp::kKeyCode].is_uint64())) {
    return Poco::Net::HTTPResponse::HTTP_OK;
  }
  const int error_code = error[CppMcp::kKeyCode].as<int>();
  if (error_code == static_cast<int>(CppMcp::JsonRpcErrorCode::InvalidParams) &&
      request != nullptr) {
    const jsoncons::json *params =
        CppMcp::findMember(*request, CppMcp::kKeyParams);
    const jsoncons::json *meta =
        params == nullptr ? nullptr
                          : CppMcp::findMember(*params, CppMcp::kKeyMeta);
    if (meta == nullptr || !CppMcpServer::isValidRequestMetaObject(*meta)) {
      return Poco::Net::HTTPResponse::HTTP_BAD_REQUEST;
    }
  }
  switch (error_code) {
    case static_cast<int>(CppMcp::JsonRpcErrorCode::MethodNotFound):
      return Poco::Net::HTTPResponse::HTTP_NOT_FOUND;  // 404 (-32601)
    case static_cast<int>(CppMcp::JsonRpcErrorCode::InvalidRequest):  // -32600
    case static_cast<int>(CppMcp::JsonRpcErrorCode::HeaderMismatch):  // -32020
    case static_cast<int>(
        CppMcp::JsonRpcErrorCode::MissingRequiredClientCapability):  // -32021
    case static_cast<int>(
        CppMcp::JsonRpcErrorCode::UnsupportedProtocolVersion):  // -32022
      return Poco::Net::HTTPResponse::HTTP_BAD_REQUEST;         // 400
    default:
      // -32602 invalid params, -32603 internal, -32000 server error, tool
      // errors, etc. are carried in a 200 body so the model/client sees them
      // in-band.
      return Poco::Net::HTTPResponse::HTTP_OK;
  }
}

enum class HeaderLookupResult : std::uint8_t { Ok, Missing, Conflict };

static HeaderLookupResult getUniqueHeaderCi(
    const Poco::Net::HTTPServerRequest &request, const std::string &name,
    std::string &out_value) {
  bool found = false;
  std::string value;
  for (auto it = request.begin(); it != request.end(); ++it) {
    if (CppMcp::asciiIEquals(it->first, name)) {
      if (!found) {
        value = it->second;
        found = true;
      } else {
        return HeaderLookupResult::Conflict;
      }
    }
  }
  if (!found) {
    return HeaderLookupResult::Missing;
  }
  out_value = std::move(value);
  return HeaderLookupResult::Ok;
}

static bool parseContentLength(const Poco::Net::HTTPServerRequest &request,
                               std::int64_t &content_length) {
  std::string raw;
  const HeaderLookupResult lookup =
      getUniqueHeaderCi(request, "Content-Length", raw);
  if (lookup == HeaderLookupResult::Missing) {
    content_length = -1;
    return true;
  }
  if (lookup == HeaderLookupResult::Conflict || raw.empty()) {
    return false;
  }

  std::uint64_t value = 0;
  for (char character : raw) {
    if (character < '0' || character > '9') {
      return false;
    }
    const std::uint64_t digit = static_cast<std::uint64_t>(character - '0');
    if (value >
        (static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) -
         digit) /
            10) {
      return false;
    }
    value = value * 10 + digit;
  }
  content_length = static_cast<std::int64_t>(value);
  return true;
}

static std::string trimAscii(std::string s) {
  size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) {
    b++;
  }
  size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
    e--;
  }
  return s.substr(b, e - b);
}

// Parses a single media range entry (e.g. "text/html; q=0.9") and returns true
// if it matches the wanted type/subtype. Returns false for invalid entries or
// zero q-values.
static bool parseMediaRangeEntry(const std::string &item,
                                 const std::string &wanted_type,
                                 const std::string &wanted_subtype) {
  const std::string trimmed = trimAscii(item);
  if (trimmed.empty()) {
    return false;
  }

  std::string range;
  double q = 1.0;
  size_t start = 0;
  while (start <= trimmed.size()) {
    const size_t semi = trimmed.find(';', start);
    std::string part = trimAscii(trimmed.substr(
        start, semi == std::string::npos ? std::string::npos : semi - start));
    if (start == 0) {
      range = CppMcp::asciiLower(part);
    } else {
      const size_t eq = part.find('=');
      if (eq != std::string::npos &&
          CppMcp::asciiLower(trimAscii(part.substr(0, eq))) == "q") {
        try {
          q = std::stod(trimAscii(part.substr(eq + 1)));
        } catch (...) {
          q = 0.0;
        }
      }
    }
    if (semi == std::string::npos) {
      break;
    }
    start = semi + 1;
  }

  if (q <= 0.0) {
    return false;
  }
  const size_t range_slash = range.find('/');
  if (range_slash == std::string::npos) {
    return false;
  }
  const std::string type = range.substr(0, range_slash);
  const std::string subtype = range.substr(range_slash + 1);
  return (type == "*" || type == wanted_type) &&
         (subtype == "*" || subtype == wanted_subtype);
}

static bool mediaRangeAllows(const std::string &header_value,
                             const std::string &media_type) {
  const std::string wanted = CppMcp::asciiLower(media_type);
  const size_t slash = wanted.find('/');
  if (slash == std::string::npos) {
    return false;
  }
  const std::string wanted_type = wanted.substr(0, slash);
  const std::string wanted_subtype = wanted.substr(slash + 1);

  std::string cur;
  for (char ch : header_value) {
    if (ch == ',') {
      if (parseMediaRangeEntry(cur, wanted_type, wanted_subtype)) {
        return true;
      }
      cur.clear();
    } else {
      cur.push_back(ch);
    }
  }
  return parseMediaRangeEntry(cur, wanted_type, wanted_subtype);
}

static bool contentTypeIs(const std::string &header_value,
                          const std::string &media_type) {
  if (header_value.empty()) {
    return false;
  }
  const size_t semi = header_value.find(';');
  const std::string actual = CppMcp::asciiLower(trimAscii(header_value.substr(
      0, semi == std::string::npos ? std::string::npos : semi)));
  return actual == CppMcp::asciiLower(media_type);
}

static bool isAllowedOrigin(const std::string &origin, int server_port) {
  return OriginPolicy::isAllowed(origin, server_port);
}

static std::pair<std::optional<std::string>, std::map<std::string, std::string>>
collectMcpParamHeaders(const Poco::Net::HTTPServerRequest &request) {
  std::map<std::string, std::string> headers;
  const std::string prefix = CppMcp::kHeaderMcpParamPrefix;
  for (auto it = request.begin(); it != request.end(); ++it) {
    if (!CppMcp::asciiStartsWithI(it->first, prefix)) {
      continue;
    }
    const std::string suffix = it->first.substr(prefix.size());
    const std::string key = CppMcp::asciiLower(suffix);
    auto existing = headers.find(key);
    if (existing != headers.end()) {
      if (existing->second != it->second) {
        return {std::string("Conflicting duplicate ") +
                    CppMcp::kHeaderMcpParamPrefix + suffix + " headers",
                {}};
      }
      continue;
    }
    headers[key] = it->second;
  }
  return {std::nullopt, std::move(headers)};
}

static std::vector<CppMcp::McpHeaderParamSpec> toolHeaderSpecsFor(
    const ServerRuntime *runtime, const std::string &tool_name) {
  if (runtime == nullptr || tool_name.empty()) {
    return {};
  }
  return runtime->toolHeaderSpecs(tool_name);
}

static std::optional<std::string> validateToolParamHeaders(
    const Poco::Net::HTTPServerRequest &request, const jsoncons::json &req,
    const ServerRuntime *runtime) {
  if (req.get_value_or<std::string>(CppMcp::kKeyMethod, std::string()) !=
      CppMcp::toString(CppMcp::MethodNames::ToolsCall)) {
    return std::nullopt;
  }
  if (!req.contains(CppMcp::kKeyParams) ||
      !req[CppMcp::kKeyParams].is_object()) {
    return std::nullopt;
  }
  const jsoncons::json &params = req[CppMcp::kKeyParams];
  const std::string tool_name =
      params.get_value_or<std::string>("name", std::string());
  const std::vector<CppMcp::McpHeaderParamSpec> specs =
      toolHeaderSpecsFor(runtime, tool_name);
  if (specs.empty()) {
    return std::nullopt;
  }

  const jsoncons::json arguments = params.get_value_or<jsoncons::json>(
      "arguments", jsoncons::json::object());
  auto [header_error, headers] = collectMcpParamHeaders(request);
  if (header_error.has_value()) {
    return header_error;
  }

  for (const CppMcp::McpHeaderParamSpec &spec : specs) {
    const jsoncons::json *body_value =
        CppMcp::findJsonAtPath(arguments, spec.path);
    const bool body_has_header_value =
        body_value &&
        CppMcp::jsonPrimitiveToMcpHeaderString(*body_value).has_value();
    const auto header_it = headers.find(CppMcp::asciiLower(spec.header_name));
    const bool header_present = header_it != headers.end();

    if (body_has_header_value && !header_present) {
      return std::string("Missing required ") + CppMcp::kHeaderMcpParamPrefix +
             spec.header_name + " header";
    }
    if (!body_has_header_value && header_present) {
      return std::string(CppMcp::kHeaderMcpParamPrefix) + spec.header_name +
             " header has no matching request body value";
    }
    if (!body_has_header_value) {
      continue;
    }

    if (CppMcp::mcpHeaderValueMatchesJsonPrimitive(*body_value,
                                                   header_it->second)) {
      continue;
    }

    const std::optional<std::string> decoded =
        CppMcp::decodeMcpRoutingHeaderValue(header_it->second);
    if (!decoded.has_value()) {
      return std::string("Malformed ") + CppMcp::kHeaderMcpParamPrefix +
             spec.header_name + " header";
    }
    if (!CppMcp::mcpHeaderValueMatchesJsonPrimitive(*body_value, *decoded)) {
      return std::string(CppMcp::kHeaderMcpParamPrefix) + spec.header_name +
             " header does not match request body value";
    }
  }
  return std::nullopt;
}

PocoTransport::PocoTransport(int port)
    : port_(port), sse_(std::make_unique<SseStreamManager>()) {}

PocoTransport::~PocoTransport() {
  requestStop();
  shutdownAndWait();
}

void PocoTransport::requestStop() {
  if (stopping_.exchange(true)) {
    return;
  }
  // Wake any blocked SSE handlers FIRST (e.g. a subscriptions/listen keepalive
  // loop). If the HTTP server were stopped before this, its destructor would
  // join those handler threads while they are still blocked waiting on their
  // sink, stalling teardown for up to a full keepalive interval per stream.
  sse_->shutdown();
  {
    std::unique_ptr<Poco::Net::HTTPServer> srv;
    {
      std::lock_guard<std::mutex> lock(server_mu_);
      srv.swap(server_);
    }
    if (srv) {
      try {
        srv->stop();
      } catch (...) {
      }
    }
    server_cv_.notify_all();
  }
}

bool PocoTransport::sendMessage(std::string_view stream_key,
                                std::string_view message_jsonObj) {
  if (stopping_.load() || stream_key.empty()) {
    return false;
  }
  // Inline responses, progress, and subscription notifications are all written
  // to the SSE sink registered under the stream key (request id or subscription
  // id). When no sink is open the message is dropped (the client did not open a
  // stream for this key).
  const bool sent =
      sse_->routeMessage(std::string(stream_key), std::string(message_jsonObj));
  if (!sent) {
    Logger::logEvent("Streamable HTTP transport has no active output stream");
  }
  const std::optional<jsoncons::json> parsed =
      CppMcp::parseJson(std::string(message_jsonObj));
  if (parsed.has_value() && parsed->is_object() &&
      parsed->contains(CppMcp::kKeyId)) {
    sse_->closeStream(std::string(stream_key));
  }
  return sent;
}

void PocoTransport::closeStream(std::string_view stream_key) {
  sse_->closeStream(std::string(stream_key));
}

class PocoRequestHandler final : public Poco::Net::HTTPRequestHandler {
 public:
  explicit PocoRequestHandler(PocoTransport *transport) : t_(transport) {}
  void handleRequest(Poco::Net::HTTPServerRequest &request,
                     Poco::Net::HTTPServerResponse &response) override {
    t_->handleHttpRequest(request, response);
  }

 private:
  PocoTransport *t_;
};

class PocoRequestHandlerFactory final
    : public Poco::Net::HTTPRequestHandlerFactory {
 public:
  explicit PocoRequestHandlerFactory(PocoTransport *transport)
      : t_(transport) {}
  Poco::Net::HTTPRequestHandler *createRequestHandler(
      const Poco::Net::HTTPServerRequest &) override {
    return new PocoRequestHandler(t_);
  }

 private:
  PocoTransport *t_;
};

bool PocoTransport::handlePublicRoute(const std::string &method,
                                      const std::string &path,
                                      Poco::Net::HTTPServerResponse &response) {
  const std::string well_known = CppMcpServer::OAuth::kProtectedResourcePath;
  const std::string configured_metadata_path = protectedResourceMetadataPath();
  const bool protected_resource_route =
      path == well_known || path == well_known + "/mcp" ||
      (!configured_metadata_path.empty() && path == configured_metadata_path);
  if (protected_resource_route) {
    const std::optional<std::string> metadata_jsonObj =
        protectedResourceMetadataJsonObj();
    if (method == Poco::Net::HTTPRequest::HTTP_OPTIONS) {
      sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_NO_CONTENT);
    } else if (method != Poco::Net::HTTPRequest::HTTP_GET) {
      sendEmptyHttpStatus(response,
                          Poco::Net::HTTPResponse::HTTP_METHOD_NOT_ALLOWED);
    } else if (!metadata_jsonObj.has_value()) {
      sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_NOT_FOUND);
    } else {
      const std::optional<jsoncons::json> parsed =
          CppMcp::jsonObjToJson(*metadata_jsonObj);
      if (!parsed.has_value()) {
        sendEmptyHttpStatus(
            response, Poco::Net::HTTPResponse::HTTP_INTERNAL_SERVER_ERROR);
      } else {
        sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_OK, *parsed);
      }
    }
    return true;
  }

  if (path != "/" && path != "/mcp") {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_NOT_FOUND);
    return true;
  }
  if (method == Poco::Net::HTTPRequest::HTTP_OPTIONS) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_NO_CONTENT);
    return true;
  }
  if (method != Poco::Net::HTTPRequest::HTTP_POST) {
    sendEmptyHttpStatus(response,
                        Poco::Net::HTTPResponse::HTTP_METHOD_NOT_ALLOWED);
    return true;
  }
  return false;
}

bool PocoTransport::validateHttpRequest(
    Poco::Net::HTTPServerRequest &request,
    Poco::Net::HTTPServerResponse &response) {
  std::string authorization;
  if (getUniqueHeaderCi(request, "Authorization", authorization) ==
      HeaderLookupResult::Conflict) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST);
    return false;
  }
  const std::string accept = request.get(CppMcp::kHeaderAccept, "");
  if (!mediaRangeAllows(accept, CppMcp::kMimeApplicationJson) ||
      !mediaRangeAllows(accept, CppMcp::kMimeTextEventStream)) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_NOT_ACCEPTABLE);
    return false;
  }
  if (!contentTypeIs(request.get("Content-Type", ""),
                     CppMcp::kMimeApplicationJson)) {
    sendEmptyHttpStatus(response,
                        Poco::Net::HTTPResponse::HTTP_UNSUPPORTED_MEDIA_TYPE);
    return false;
  }
  if (approximateHeaderBytes(request) > CppMcp::kStreamableHttpMaxHeaderBytes) {
    sendEmptyHttpStatus(
        response,
        CppMcp::toInt(CppMcp::HttpStatus::RequestHeaderFieldsTooLarge),
        "Request Header Fields Too Large");
    return false;
  }
  std::int64_t content_length = -1;
  if (!parseContentLength(request, content_length)) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST);
    return false;
  }
  if (content_length > 0 && static_cast<std::size_t>(content_length) >
                                CppMcp::kStreamableHttpMaxBodyBytes) {
    sendEmptyHttpStatus(response,
                        CppMcp::toInt(CppMcp::HttpStatus::PayloadTooLarge),
                        "Payload Too Large");
    return false;
  }
  return true;
}

bool PocoTransport::validateRoutingHeaders(
    const Poco::Net::HTTPServerRequest &request,
    Poco::Net::HTTPServerResponse &response,
    const jsoncons::json &parsed_request, std::string &protocol_version) {
  const jsoncons::json request_id =
      CppMcp::getMemberOr(parsed_request, CppMcp::kKeyId, nullptr);
  const std::string body_method = parsed_request.get_value_or<std::string>(
      CppMcp::kKeyMethod, std::string());

  std::string raw_header_version;
  const HeaderLookupResult version_lookup = getUniqueHeaderCi(
      request, CppMcp::kHeaderMcpProtocolVersion, raw_header_version);
  if (version_lookup != HeaderLookupResult::Ok) {
    const std::string message =
        version_lookup == HeaderLookupResult::Missing
            ? "Missing MCP-Protocol-Version header"
            : "Conflicting duplicate MCP-Protocol-Version headers";
    sendJsonResponse(
        response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
        McpWireProtocol::makeJsonRpcErrorResponse(
            request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch, message));
    return false;
  }

  const std::string header_version =
      ProtocolVersionPolicy::normalize(raw_header_version);
  const std::string meta_version =
      CppMcp::mcpMessageProtocolVersion(parsed_request);
  if (header_version.empty()) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         "Malformed MCP-Protocol-Version header"));
    return false;
  }
  if (!CppMcp::isSupportedMcpProtocolVersion(header_version)) {
    jsoncons::json error = McpWireProtocol::makeJsonRpcErrorResponse(
        request_id, CppMcp::JsonRpcErrorCode::UnsupportedProtocolVersion,
        "Unsupported protocol version");
    jsoncons::json supported(jsoncons::json_array_arg);
    for (const char *version : CppMcp::kSupportedMcpProtocolVersions) {
      supported.push_back(std::string(version));
    }
    error[CppMcp::kKeyError][CppMcp::kKeyData]["supported"] =
        std::move(supported);
    error[CppMcp::kKeyError][CppMcp::kKeyData]["requested"] = header_version;
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     error);
    return false;
  }
  if (!meta_version.empty() && meta_version != header_version) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         "MCP-Protocol-Version header does not match _meta "
                         "protocol version"));
    return false;
  }

  std::string raw_header_method;
  const HeaderLookupResult method_lookup =
      getUniqueHeaderCi(request, CppMcp::kHeaderMcpMethod, raw_header_method);
  if (method_lookup != HeaderLookupResult::Ok) {
    const std::string message =
        method_lookup == HeaderLookupResult::Missing
            ? "Missing Mcp-Method header"
            : "Conflicting duplicate Mcp-Method headers";
    sendJsonResponse(
        response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
        McpWireProtocol::makeJsonRpcErrorResponse(
            request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch, message));
    return false;
  }
  const std::optional<std::string> header_method =
      CppMcp::decodeMcpRoutingHeaderValue(raw_header_method);
  if (!header_method.has_value() || *header_method != body_method) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         header_method.has_value()
                             ? "Mcp-Method header does not match body method"
                             : "Malformed Mcp-Method header"));
    return false;
  }

  const std::string expected_name =
      CppMcp::mcpMessageRoutingName(parsed_request);
  std::string raw_header_name;
  const HeaderLookupResult name_lookup =
      getUniqueHeaderCi(request, CppMcp::kHeaderMcpName, raw_header_name);
  if (name_lookup == HeaderLookupResult::Conflict) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         "Conflicting duplicate Mcp-Name headers"));
    return false;
  }
  const bool has_name = name_lookup == HeaderLookupResult::Ok;
  if (CppMcp::mcpMethodRequiresRoutingName(body_method) && !has_name) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         "Missing Mcp-Name header"));
    return false;
  }
  if (has_name) {
    const std::optional<std::string> header_name =
        CppMcp::decodeMcpRoutingHeaderValue(raw_header_name);
    if (!header_name.has_value() || *header_name != expected_name) {
      sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                       McpWireProtocol::makeJsonRpcErrorResponse(
                           request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                           header_name.has_value()
                               ? "Mcp-Name header does not match request target"
                               : "Malformed Mcp-Name header"));
      return false;
    }
  }

  const std::optional<std::string> parameter_error =
      validateToolParamHeaders(request, parsed_request, serverRuntime());
  if (parameter_error.has_value()) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeJsonRpcErrorResponse(
                         request_id, CppMcp::JsonRpcErrorCode::HeaderMismatch,
                         *parameter_error));
    return false;
  }

  protocol_version = meta_version.empty() ? header_version : meta_version;
  return true;
}

void PocoTransport::serveSubscriptionStream(
    Poco::Net::HTTPServerResponse &response, const jsoncons::json &request,
    const std::string &stream_key) {
  auto sink = sse_->registerPendingSink(stream_key);
  const std::optional<std::string> response_jsonObj =
      messageHandler()(CppMcp::dumpCompact(request));
  if (response_jsonObj.has_value()) {
    const std::optional<jsoncons::json> dispatch_response =
        CppMcp::parseJson(*response_jsonObj);
    sse_->closeSinkIfMatch(stream_key, sink);
    if (!dispatch_response.has_value() || !dispatch_response->is_object()) {
      sendEmptyHttpStatus(response,
                          Poco::Net::HTTPResponse::HTTP_INTERNAL_SERVER_ERROR);
    } else {
      sendJsonResponse(response,
                       httpStatusForResponse(*dispatch_response, &request),
                       *dispatch_response);
    }
    return;
  }

  response.setStatus(Poco::Net::HTTPResponse::HTTP_OK);
  response.setContentType(CppMcp::kMimeTextEventStream);
  response.set("Cache-Control", "no-cache");
  response.set("Connection", "keep-alive");
  response.set("X-Accel-Buffering", "no");
  response.set(CppMcp::kHeaderAcceptPost, CppMcp::kAcceptPostValue);
  response.setChunkedTransferEncoding(true);
  std::ostream &output = response.send();
  if (!sse_->attachSink(sink, output)) {
    sse_->closeSinkIfMatch(stream_key, sink);
    if (serverRuntime() != nullptr) {
      serverRuntime()->onStreamClosed(stream_key);
    }
    return;
  }

  monitorStream(sink, stream_key);
}

void PocoTransport::monitorStream(
    const std::shared_ptr<SseStreamManager::Sink> &sink,
    const std::string &stream_key) {
  constexpr auto kKeepaliveInterval = std::chrono::seconds(15);
  std::unique_lock<std::mutex> lock(sink->mu);
  while (!sink->closed && !stopping_.load()) {
    if (sink->cv.wait_for(lock, kKeepaliveInterval) !=
        std::cv_status::timeout) {
      continue;
    }
    if (sink->out == nullptr) {
      sink->closed = true;
      break;
    }
    lock.unlock();
    bool write_failed = false;
    {
      std::lock_guard<std::mutex> write_lock(sink->write_mu);
      std::ostream *sink_output = nullptr;
      {
        std::lock_guard<std::mutex> state_lock(sink->mu);
        if (!sink->closed) {
          sink_output = sink->out;
        }
      }
      if (sink_output != nullptr) {
        try {
          (*sink_output) << ": keepalive\n\n";
          sink_output->flush();
        } catch (...) {
          write_failed = true;
        }
      }
    }
    lock.lock();
    if (write_failed) {
      sink->closed = true;
      sink->cv.notify_all();
    }
  }
  lock.unlock();
  sse_->closeSinkIfMatch(stream_key, sink);
  if (serverRuntime() != nullptr) {
    serverRuntime()->onStreamClosed(stream_key);
  }
}

void PocoTransport::serveRequestStream(Poco::Net::HTTPServerResponse &response,
                                       const jsoncons::json &request,
                                       const std::string &stream_key) {
  response.setStatus(Poco::Net::HTTPResponse::HTTP_OK);
  response.setContentType(CppMcp::kMimeTextEventStream);
  response.set("Cache-Control", "no-cache");
  response.set("Connection", "keep-alive");
  response.set("X-Accel-Buffering", "no");
  response.set(CppMcp::kHeaderAcceptPost, CppMcp::kAcceptPostValue);
  response.setChunkedTransferEncoding(true);
  std::ostream &output = response.send();
  auto sink = sse_->registerSink(stream_key, output);
  if (!executeRequestAsync(CppMcp::dumpCompact(request))) {
    const jsoncons::json failure = McpWireProtocol::makeInternalErrorResponse(
        request[CppMcp::kKeyId], "Server is shutting down");
    sendMessage(stream_key, CppMcp::dumpCompact(failure));
  }
  monitorStream(sink, stream_key);
}

void PocoTransport::dispatchAcceptedRequest(
    Poco::Net::HTTPServerResponse &response, const std::string &method,
    AdmitOutcome outcome) {
  const std::optional<jsoncons::json> denial =
      parseOptionalObject(outcome.denial_jsonObj);
  if (outcome.action == AdmitAction::Reject) {
    if (outcome.denial_is_auth) {
      const int status = outcome.http_status > 0 ? outcome.http_status : 401;
      const std::string challenge =
          isSafeHttpHeaderValue(outcome.www_authenticate)
              ? outcome.www_authenticate
              : std::string();
      if (!challenge.empty()) {
        response.set("WWW-Authenticate", challenge);
      }
      if (denial.has_value()) {
        sendJsonResponse(
            response, static_cast<Poco::Net::HTTPResponse::HTTPStatus>(status),
            *denial);
      } else {
        // Callback text belongs in JSON-RPC errors, not the HTTP reason phrase.
        // Using the standard status reason also prevents header injection when
        // a denied no-id notification carries untrusted application text.
        sendEmptyHttpStatus(response, status, {}, challenge);
      }
    } else if (denial.has_value()) {
      sendJsonResponse(response, httpStatusForResponse(*denial), *denial);
    } else {
      sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_ACCEPTED);
    }
    return;
  }

  const std::optional<jsoncons::json> admitted_request =
      parseOptionalObject(outcome.request_jsonObj);
  if (!admitted_request.has_value()) {
    sendEmptyHttpStatus(response,
                        Poco::Net::HTTPResponse::HTTP_INTERNAL_SERVER_ERROR);
    return;
  }
  const std::string &request_jsonObj = *outcome.request_jsonObj;
  if (outcome.action == AdmitAction::DispatchNoResponse) {
    (void)messageHandler()(request_jsonObj);
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_ACCEPTED);
    return;
  }

  const std::string stream_key =
      McpWireProtocol::jsonRpcIdKeyOrEmpty(*admitted_request);
  const bool subscription =
      method == CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen);
  const bool progress =
      !McpWireProtocol::extractProgressToken(*admitted_request).is_null();
  const bool cancellable_tool =
      method == CppMcp::toString(CppMcp::MethodNames::ToolsCall);
  if (stream_key.empty() || (!subscription && !progress)) {
    if (!stream_key.empty() && cancellable_tool) {
      serveRequestStream(response, *admitted_request, stream_key);
      return;
    }
    const std::optional<std::string> response_jsonObj =
        messageHandler()(request_jsonObj);
    if (response_jsonObj.has_value()) {
      const std::optional<jsoncons::json> dispatch_response =
          CppMcp::parseJson(*response_jsonObj);
      if (!dispatch_response.has_value() || !dispatch_response->is_object()) {
        sendEmptyHttpStatus(
            response, Poco::Net::HTTPResponse::HTTP_INTERNAL_SERVER_ERROR);
      } else {
        sendJsonResponse(
            response,
            httpStatusForResponse(*dispatch_response, &*admitted_request),
            *dispatch_response);
      }
    } else {
      sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_ACCEPTED);
    }
    return;
  }

  if (subscription) {
    serveSubscriptionStream(response, *admitted_request, stream_key);
  } else {
    serveRequestStream(response, *admitted_request, stream_key);
  }
}

void PocoTransport::handleHttpRequest(Poco::Net::HTTPServerRequest &request,
                                      Poco::Net::HTTPServerResponse &response) {
  response.set("Access-Control-Allow-Origin", "*");
  response.set("Access-Control-Allow-Methods", "POST, OPTIONS");
  response.set("Access-Control-Allow-Headers",
               "Content-Type, MCP-Protocol-Version, Mcp-Method, Mcp-Name, "
               "Mcp-Param-*, Accept, Origin, Authorization");

  std::string origin;
  const HeaderLookupResult origin_lookup =
      getUniqueHeaderCi(request, CppMcp::kHeaderOrigin, origin);
  if (origin_lookup == HeaderLookupResult::Conflict ||
      !isAllowedOrigin(
          origin_lookup == HeaderLookupResult::Missing ? std::string() : origin,
          port_)) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_FORBIDDEN);
    return;
  }

  std::string path = request.getURI();
  const std::size_t query = path.find('?');
  if (query != std::string::npos) {
    path.resize(query);
  }
  if (path.empty()) {
    path = "/";
  }

  const std::string method = request.getMethod();
  if (handlePublicRoute(method, path, response) ||
      !validateHttpRequest(request, response)) {
    return;
  }

  std::int64_t content_length = -1;
  if (!parseContentLength(request, content_length)) {
    sendEmptyHttpStatus(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST);
    return;
  }
  std::string body;
  if (content_length > 0) {
    body.reserve(static_cast<std::size_t>(content_length));
  }
  char buffer[8192];
  while (request.stream().good()) {
    request.stream().read(buffer, sizeof(buffer));
    const std::streamsize count = request.stream().gcount();
    if (count <= 0) {
      break;
    }
    body.append(buffer, static_cast<std::size_t>(count));
    if (body.size() > CppMcp::kStreamableHttpMaxBodyBytes) {
      sendEmptyHttpStatus(response,
                          CppMcp::toInt(CppMcp::HttpStatus::PayloadTooLarge),
                          "Payload Too Large");
      return;
    }
  }

  const std::optional<jsoncons::json> parsed = CppMcp::parseJson(body);
  if (!parsed.has_value()) {
    sendJsonResponse(response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
                     McpWireProtocol::makeParseErrorResponse());
    return;
  }
  if (!parsed->is_object()) {
    sendJsonResponse(
        response, Poco::Net::HTTPResponse::HTTP_BAD_REQUEST,
        McpWireProtocol::makeInvalidRequestResponse(
            nullptr, "Invalid Request: expected a single JSON-RPC object"));
    return;
  }
  if (!messageHandler()) {
    sendEmptyHttpStatus(response,
                        Poco::Net::HTTPResponse::HTTP_INTERNAL_SERVER_ERROR);
    return;
  }

  std::string protocol_version;
  if (!validateRoutingHeaders(request, response, *parsed, protocol_version)) {
    return;
  }
  const std::string body_method =
      parsed->get_value_or<std::string>(CppMcp::kKeyMethod, std::string());
  AdmitOutcome outcome =
      admitRequest("http", body, [&](std::string_view payload) {
        const std::optional<jsoncons::json> parsed_payload =
            CppMcp::parseJson(std::string(payload));
        return makeHttpAuthContext(
            request, protocol_version, path, body.size(),
            parsed_payload.value_or(jsoncons::json(nullptr)));
      });
  dispatchAcceptedRequest(response, body_method, std::move(outcome));
}

void PocoTransport::start() {
  if (stopping_.load()) {
    return;
  }

  Poco::Net::ServerSocket sock(
      Poco::Net::SocketAddress("127.0.0.1", static_cast<Poco::UInt16>(port_)));
  auto params = new Poco::Net::HTTPServerParams();
  params->setMaxQueued(64);
  params->setMaxThreads(16);

  auto factory = new PocoRequestHandlerFactory(this);
  auto srv = std::make_unique<Poco::Net::HTTPServer>(factory, sock, params);
  {
    std::lock_guard<std::mutex> lock(server_mu_);
    if (stopping_.load()) {
      return;
    }
    server_ = std::move(srv);
    server_->start();
  }
  Logger::logEvent("Streamable HTTP transport started on http://127.0.0.1:" +
                   std::to_string(port_));

  std::unique_lock<std::mutex> lk(server_mu_);
  server_cv_.wait(lk, [&] { return stopping_.load(); });
}

}  // namespace CppMcpServer
