// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"
#include "server/Handler/RequestContext.h"

#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace CppMcpServer {

class MCPServer;
/**
 * @brief Public base for extension-defined JSON-RPC methods.
 *
 * Built-in MCP methods use private wire handlers. Application handlers receive
 * typed request metadata and one serialized params object, then return either a
 * serialized result object or an explicit JSON-RPC error.
 *
 * The method-name list and owning-server binding are hidden behind a PIMPL so
 * custom handlers can be compiled independently from server internals.
 */
class MethodHandler {
 public:
  /** Successful serialized JSON object result or explicit JSON-RPC error. */
  using Result = std::variant<std::string, CppMcp::JsonRpcError>;

  /**
   * @brief Constructs a handler for the supplied method names.
   * @param method_names MCP or extension methods handled by this instance.
   * @throws std::bad_alloc if internal storage allocation fails.
   */
  explicit MethodHandler(std::vector<std::string> method_names);

  /**
   * @brief Destroys the handler and unregisters no global state by itself.
   */
  virtual ~MethodHandler();

  /**
   * @brief Returns the MCP methods implemented by this handler.
   * @return Immutable method-name list consumed by
   * `MCPServer::registerMethodHandler`.
   */
  const std::vector<std::string> &methodNames() const noexcept;

  /**
   * @brief Handles one method listed by `methodNames()`.
   * @param ctx Validated per-request protocol and authorization context.
   * @param params_jsonObj Method params without protocol `_meta`.
   * @return Serialized result object or explicit JSON-RPC error.
   */
  virtual Result handle(const RequestContext &ctx,
                        const std::string &params_jsonObj) = 0;

  /**
   * @brief Hook fired when a notifications/cancelled targets an in-flight
   * request id.
   *
   * Override to stop work and free resources for the cancelled request
   * (basic/patterns/cancellation.md). Returns false by default (not handled).
   * @param request_id JSON-RPC request id referenced by
   * `notifications/cancelled`.
   * @return True if cancellation was accepted by this handler.
   * @throws Implementations should not throw; uncaught exceptions are handled
   * by callers.
   */
  virtual bool onNotificationCancelCall(const CppMcp::RequestId &request_id);

  /**
   * @brief Hook fired when a response/subscription stream closes.
   *
   * For HTTP this fires when the SSE stream for `stream_key` ends (client
   * disconnect or server shutdown); handlers holding per-stream state (e.g. a
   * `subscriptions/listen` subscription keyed by the listen request id) should
   * release it here. Default is a no-op.
   * @param stream_key Stream identifier (request id / subscription id key).
   */
  virtual void onStreamClosed(const std::string &stream_key);

  /**
   * @brief Emits a JSON-RPC notification frame.
   *
   * In the stateless model the destination is a stream key: a
   * `subscriptions/listen` subscription id for out-of-band notifications, or a
   * request id for messages emitted inline on a request's response stream
   * (e.g. progress). RpcBase-derived objects delegate here so concrete
   * implementations do not need direct MCPServer access.
   * @param stream_key Subscription id or request id identifying the target
   * stream.
   * @param method JSON-RPC method name to send.
   * @param params_jsonObj Complete serialized JSON-RPC params object.
   * @return True when the transport accepted the notification.
   */
  bool sendNotification(const std::string &stream_key,
                        const std::string &method,
                        const std::string &params_jsonObj = "{}") const;
  /**
   * @brief Emits a notifications/progress for an active progress token.
   *
   * The server suppresses stale/regressing values so progress MUST increase and
   * MUST stop after completion (basic/patterns/progress.md).
   * @param stream_key Request id whose response stream carries the progress.
   * @param progress_token Progress token originally supplied in request
   * `_meta`.
   * @param progress Monotonically increasing progress value.
   * @param total Optional total value; zero omits the field.
   * @param message Optional human-readable status message.
   * @return False when the destination is unavailable, the token is not active,
   * or the value is invalid/non-monotonic.
   */
  bool sendProgressNotification(const std::string &stream_key,
                                const CppMcp::ProgressToken &progress_token,
                                double progress, double total = 0.0,
                                const std::string &message = "") const;

  /**
   * @brief Emits a resource update through the owning server.
   * @param uri Updated resource URI.
   * @return True when at least one matching subscriber accepted it.
   */
  bool notifyResourceUpdated(const std::string &uri) const;

  /**
   * @brief Emits a request-scoped MCP log notification.
   * @param context Current typed request context.
   * @param level Log severity.
   * @param logger Optional logger name.
   * @param data_jsonval Arbitrary serialized JSON value.
   * @return True when the log was emitted.
   */
  bool sendLogMessage(const RequestContext &context, CppMcp::LogLevel level,
                      const std::string &logger,
                      const std::string &data_jsonval) const;

 protected:
  /**
   * @brief Returns the owning MCP server bound during registration.
   * @return Mutable server facade.
   * @throws Assertion failure if the handler has not been bound.
   */
  MCPServer &getServer();

  /**
   * @brief Returns the owning MCP server bound during registration.
   * @return Immutable server facade.
   * @throws Assertion failure if the handler has not been bound.
   */
  const MCPServer &getServer() const;

 public:
  /**
   * @brief Binds this handler to its owning server during registration.
   * @param s Server facade that owns dispatch for this handler; may be nullptr
   * during teardown.
   * @return False when the handler is already bound to another server.
   * @note Public only so `MCPServer` can bind without friendship; application
   * code should not call it.
   */
  bool bindServer(MCPServer *s);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
