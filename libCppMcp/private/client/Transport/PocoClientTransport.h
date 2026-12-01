// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/Transport/Transport.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace Poco {
namespace Net {
class HTTPClientSession;
}  // namespace Net
}  // namespace Poco

namespace CppMcpClient {

/**
 * @brief MCP Streamable HTTP client transport (stateless, POST-only).
 *
 * Stateless model (SEP-2567/2575/2243): there is no session id and no standing
 * GET SSE channel. Each `sendMessage` is a single POST. The response is either
 * a single JSON object or an SSE stream (used for progress and
 * subscriptions/listen); in both cases every JSON-RPC message parsed from the
 * response is delivered to the inbound message handler. The per-request `_meta`
 * (including the protocol version) is set by MCPClient; this transport also
 * mirrors the version into the `MCP-Protocol-Version` routing header
 * (SEP-2243).
 */
class PocoClientTransport final : public Transport {
 public:
  explicit PocoClientTransport(std::string server_url,
                               std::string protocol_version = "");

  ~PocoClientTransport() override;

  bool start() override;
  void stop() override;
  bool cancelRequest(const CppMcp::RequestId &request_id) override;
  SendResult sendMessage(std::string_view message_jsonObj) override;

  void updateToolDefinitions(
      const std::vector<CppMcp::ToolDefinition> &tools) override;

 private:
  class HeaderSchemaCache;

  // Reads an SSE response body, delivering each parsed JSON-RPC message frame
  // to the handler. Used when the server answers a POST with text/event-stream.
  bool consumeSseBody(std::istream &rs,
                      const std::optional<CppMcp::RequestId> &request_id);
  // Parses one buffered SSE event (`event:` type + accumulated `data:` lines)
  // and, when it is a `message` event carrying a JSON object, delivers it to
  // the inbound handler. Clears `event_type`/`data_lines` for the next event.
  bool dispatchSseEvent(std::string &event_type,
                        std::vector<std::string> &data_lines,
                        std::size_t &event_bytes,
                        const std::optional<CppMcp::RequestId> &request_id);
  void removeActiveSession(
      const std::string &id_key,
      const std::shared_ptr<Poco::Net::HTTPClientSession> &session);
  std::shared_ptr<Poco::Net::HTTPClientSession> createSession() const;

  std::string server_url_;
  std::string protocol_version_;

  std::atomic<bool> stopping_{false};

  // Tracks the active POST session so stop() can abort a blocking SSE read.
  mutable std::mutex session_mu_;
  std::vector<std::shared_ptr<Poco::Net::HTTPClientSession>> active_sessions_;
  std::map<std::string, std::shared_ptr<Poco::Net::HTTPClientSession>>
      sessions_by_id_;
  std::set<std::string> cancelled_requests_;

  std::unique_ptr<HeaderSchemaCache> header_schema_cache_;
};

}  // namespace CppMcpClient
