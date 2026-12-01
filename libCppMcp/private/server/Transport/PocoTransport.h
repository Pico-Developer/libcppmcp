// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Transport/SseStreamManager.h"

#include "server/Transport/Transport.h"

#include <Poco/Net/HTTPServer.h>
#include <atomic>
#include <condition_variable>
#include <jsoncons/json.hpp>
#include <memory>
#include <mutex>
#include <string>

namespace Poco {
namespace Net {
class HTTPServerRequest;
class HTTPServerResponse;
}  // namespace Net
}  // namespace Poco

namespace CppMcpServer {

/**
 * @brief Streamable HTTP transport (MCP 2026-07-28, stateless) using POCO Net.
 *
 * Internal/private transport: callers never name this type directly; it is
 * selected when `ServerCreateInfo::transportKind` equals
 * `CppMcp::TransportKind::StreamableHttp` (with `port`). Serves one MCP
 * endpoint that is POST-only (plus OPTIONS for CORS and an unauthenticated GET
 * for RFC 9728 protected resource metadata).
 *
 * Stateless model (SEP-2567/2575/2243): each POST is one JSON-RPC message; the
 * response is either a single JSON object or, when the handler emits inline
 * notifications/progress (or it is a subscriptions/listen stream), an SSE
 * stream whose final frame is the result. SEP-2243 routing headers
 * (`MCP-Protocol-Version`, `Mcp-Method`, `Mcp-Name`) are validated against the
 * body.
 *
 * POCO is mandatory for this build.
 */
class PocoTransport final : public Transport {
 public:
  explicit PocoTransport(int port);
  ~PocoTransport() override;

  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override;
  void closeStream(std::string_view stream_key) override;
  void start() override;

  // Handles one HTTP request. Public so the (stateless) POCO request-handler
  // shim can forward to it without needing friend access to transport
  // internals.
  void handleHttpRequest(Poco::Net::HTTPServerRequest &request,
                         Poco::Net::HTTPServerResponse &response);

 private:
  void requestStop() override;
  bool handlePublicRoute(const std::string &method, const std::string &path,
                         Poco::Net::HTTPServerResponse &response);
  bool validateHttpRequest(Poco::Net::HTTPServerRequest &request,
                           Poco::Net::HTTPServerResponse &response);
  bool validateRoutingHeaders(const Poco::Net::HTTPServerRequest &request,
                              Poco::Net::HTTPServerResponse &response,
                              const jsoncons::json &parsed_request,
                              std::string &protocol_version);
  void dispatchAcceptedRequest(Poco::Net::HTTPServerResponse &response,
                               const std::string &method, AdmitOutcome outcome);
  void serveSubscriptionStream(Poco::Net::HTTPServerResponse &response,
                               const jsoncons::json &request,
                               const std::string &stream_key);
  void serveRequestStream(Poco::Net::HTTPServerResponse &response,
                          const jsoncons::json &request,
                          const std::string &stream_key);
  void monitorStream(const std::shared_ptr<SseStreamManager::Sink> &sink,
                     const std::string &stream_key);

  int port_;
  std::atomic<bool> stopping_{false};

  // Owns SSE sinks keyed by stream key (request id or subscription id).
  std::unique_ptr<SseStreamManager> sse_;

  std::unique_ptr<Poco::Net::HTTPServer> server_;
  std::mutex server_mu_;
  std::condition_variable server_cv_;
};

}  // namespace CppMcpServer
