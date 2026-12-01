// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MCPTypes.h"
#include "server/Handler/MethodHandler.h"
#include "server/RateLimiter.h"
#include "server/Transport/MCPOAuth.h"
#include "server/Transport/Transport.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @namespace CppMcpServer
 * @brief MCP server lifecycle, extensible RPC objects, transports, and
 * security services.
 */
namespace CppMcpServer {

class MCPServer;
class RpcBase;
class Tool;
class ResourceTemplate;
class RateLimiter;
class ToolsHandler;
class ResourcesHandler;
class PromptsHandler;
class CompletionHandler;
struct RequestContext;

/**
 * @brief All configuration an `MCPServer` needs, supplied once at construction.
 *
 * The MCP data these fields describe (identity, discovery metadata, transport,
 * auth, and initial rate-limit policy) does not change after the server is
 * created, so it is passed in here rather than through post-construction
 * setters. The transport is selected inline (`transportKind`/`port`/
 * `customTransport`). Per-method and per-object rate-limit rules are still
 * added at runtime through `MCPServer::rateLimiter()`.
 */
struct ServerCreateInfo {
  // --- Identity (required) ---
  /**
   * Complete `serverInfo` metadata stamped into successful result `_meta`.
   *
   * `name` is required. `version` defaults to "0.0.1" when left unset. Optional
   * website and icon values are validated during construction.
   */
  CppMcp::Implementation implementation;

  // --- Transport selection ---
  /** Built-in or custom transport selection. */
  CppMcp::TransportKind transportKind = CppMcp::TransportKind::Stdio;
  /**
   * Listen port used only by Streamable HTTP.
   */
  int port = 8080;
  /**
   * Application transport used only by `transportKind == Custom`.
   *
   * The server retains shared ownership for its lifetime. A custom transport
   * may outlive the server if the application keeps another `shared_ptr`.
   */
  std::shared_ptr<Transport> customTransport = nullptr;

  // --- Optional discovery metadata (serverInfo + instructions) ---
  /** Optional human-readable `server/discover` instructions. */
  std::string instructions;
  // --- Optional auth ---
  /** Custom authentication callback (runs after built-in OAuth when enabled).
   */
  CppMcpServer::CustomAuthenticationCallback authenticationCallback;
  /** Custom authorization callback (runs after built-in OAuth when enabled). */
  CppMcpServer::CustomAuthorizationCallback authorizationCallback;
  /**
   * When set, enables the built-in OAuth 2.0 protected-resource framework.
   */
  std::optional<CppMcpServer::OAuth::OAuthConfig> oauth;

  // --- Optional initial rate-limit policy ---
  /**
   * Initial global rate-limit configuration (enable + scope + default rule).
   * Per-method/per-object rules are added later via `MCPServer::rateLimiter()`.
   */
  std::optional<RateLimitConfig> rateLimit;
};

/**
 * @brief Facade for building a Model Context Protocol server in C++.
 *
 * `MCPServer` retains the selected transport, enforces JSON-RPC 2.0 and MCP
 * stateless request rules, advertises server capabilities through
 * `server/discover`, parses each request's `_meta` into `RequestContext`, and
 * dispatches application-facing MCP surfaces to Tools, Resources, Prompts, and
 * Completion handlers. Discovery, subscriptions, cancellation notifications,
 * and task plumbing are routed through private
 * handlers and facade helpers.
 *
 * Implemented MCP surfaces include `server/discover`, tools/tasks, prompts,
 * resources/templates, completion, `subscriptions/listen`, progress
 * notifications, cancellation notifications, MRTR `input_required`, and the
 * tasks extension.
 *
 * Thread-safety:
 * - Registration/unregistration APIs are safe to call concurrently with request
 * handling.
 * - Request handlers iterate over snapshots of registries to avoid iterator
 * invalidation.
 */
class MCPServer {
 public:
  /**
   * @brief Constructs an MCPServer from a `ServerCreateInfo`.
   *
   * All server configuration (identity, transport, discovery metadata, auth,
   * and initial rate-limit policy) is supplied up front and does not change
   * afterward. The transport defaults to stdio; set `transportKind`/`port` for
   * Streamable HTTP or supply `customTransport` with
   * `transportKind == CppMcp::TransportKind::Custom`.
   * @param info Server configuration.
   * @throws std::invalid_argument if identity, discovery metadata, or the
   * selected transport configuration is invalid.
   * @throws std::bad_alloc if the server or selected transport cannot allocate
   * internal state.
   */
  explicit MCPServer(ServerCreateInfo info);
  /**
   * @brief Stops owned state and destroys handlers after transport teardown.
   *
   * Destroy the server from an application control thread, not from a server
   * request or Task worker.
   */
  ~MCPServer();

  /**
   * @brief Starts the underlying transport event loop, blocking the current
   * thread.
   *
   * A server instance is single-run. After `stop()` has been requested,
   * calling `start()` again throws.
   * @throws Transport implementations may propagate startup or I/O exceptions.
   */
  void start();

  /**
   * @brief Requests terminal server shutdown and waits for admitted work.
   *
   * Unblocks a concurrent `start()`, closes subscriptions, stops accepting new
   * transport requests, and waits for request/task workers to finish.
   * Idempotent and safe to call from another thread.
   * @throws std::logic_error if called from a server request or Task worker.
   * @throws Transport or notification-delivery exceptions after all shutdown
   * phases have run and the server has reached its terminal stopped state.
   */
  void stop();

  // ---------------------------------------------------------------------
  // MCP object registration
  // ---------------------------------------------------------------------

  /**
   * @brief Registers an MCP object (Tool, Resource, ResourceProvider,
   * ResourceTemplate, Prompt, or CompletionProvider) with the server.
   *
   * The object's concrete type is detected at runtime and routed to the
   * matching internal surface handler, which advertises it and (where
   * applicable) broadcasts a `notifications/<surface>/list_changed`. Keep the
   * returned-from-`make_shared` pointer if you intend to `unregister` it later.
   * @param object Non-null MCP object; ownership is shared with the server.
   * @return True when registered; false when null, invalid, duplicate,
   * already bound to another server, or not a recognized type.
   * @throws std::bad_alloc if the internal registry cannot allocate.
   */
  bool registerObject(const std::shared_ptr<RpcBase> &object);

  /**
   * @brief Unregisters a previously registered MCP object by identity.
   *
   * Pass the same `shared_ptr` you registered. The concrete type is detected at
   * runtime and routed to the owning handler; removal drops any per-object
   * rate-limit rule and broadcasts the surface's `list_changed` when
   * applicable.
   * @param object The exact object instance to remove.
   * @return True when an instance was removed; false when `object` is null, not
   * a recognized type, or was not registered.
   */
  bool unregisterObject(const std::shared_ptr<RpcBase> &object);

  /**
   * @brief Registers or replaces a method handler for its declared names.
   *
   * User-defined handlers must not override built-in MCP method names.
   * @param handler Handler whose `methodNames()` should be exposed.
   * @return True if the handler was fully registered; false if it conflicts
   * with internal methods or is already bound to another server.
   * @throws std::bad_alloc if registry allocation fails.
   */
  bool registerMethodHandler(const std::shared_ptr<MethodHandler> &handler);

  /** @brief Returns `serverInfo.name` stamped into result metadata.
   * @return Server name. */
  const std::string &getServerName() const;
  /** @brief Returns `serverInfo.version` stamped into result metadata.
   * @return Server version. */
  const std::string &getServerVersion() const;
  /** @brief Returns optional `server/discover` instructions (from
   * `ServerCreateInfo::instructions`). @return Current instruction text. */
  std::string getServerInstructions() const;

  /** @brief Returns the MCP `serverInfo` (Implementation) stamped under
   * `result._meta.io.modelcontextprotocol/serverInfo`, including optional
   * metadata supplied at construction.
   * @return Immutable typed server implementation metadata. */
  const CppMcp::Implementation &getServerInfo() const;

  /**
   * @brief Registers (or replaces) an experimental, non-standard server
   * capability advertised under `server/discover` capabilities.experimental.
   *
   * `value_jsonObj` MUST contain one JSON object per the
   * `ServerCapabilities.experimental` schema.
   * @param key Experimental capability key.
   * @param value_jsonObj Serialized capability descriptor object.
   * @return True if registered; false if `key` is empty or `value_jsonObj` is
   * not a valid serialized JSON object.
   */
  bool registerExperimentalCapability(const std::string &key,
                                      std::string value_jsonObj);
  /**
   * @brief Removes a registered experimental server capability.
   * @param key Experimental capability key. @return True if a capability was
   * removed.
   */
  bool unregisterExperimentalCapability(const std::string &key);
  /**
   * @brief Returns the registered experimental server capabilities.
   * @return Owned map of capability names to serialized JSON objects.
   */
  std::map<std::string, std::string> experimentalCapabilitiesJsonObj() const;

  /**
   * @brief Accesses the server-owned rate limiter.
   *
   * Rate limiting is disabled by default. Configure it through the returned
   * `RateLimiter`, for example `server.rateLimiter().setConfig(config)` or
   * `server.rateLimiter().setEnabled(true)`.
   * @return Mutable server-owned limiter.
   */
  RateLimiter &rateLimiter();
  /**
   * @brief Accesses the server-owned rate limiter.
   * @return Immutable server-owned limiter.
   */
  const RateLimiter &rateLimiter() const;

  /**
   * @brief Constructs and sends a JSON-RPC notification on a stream.
   *
   * `stream_key` is a request id (inline response-stream messages such as
   * progress) or a subscription id (out-of-band notifications).
   * @param stream_key Stream identifier.
   * @param method JSON-RPC method name.
   * @param params_jsonObj JSON-RPC params object.
   * @return True if the notification was admitted for transport send.
   */
  bool sendNotification(const std::string &stream_key,
                        const std::string &method,
                        const std::string &params_jsonObj = "{}");

  /**
   * @brief Broadcast an MCP notification to all matching subscription streams.
   *
   * Handlers use this for `notifications/<surface>/list_changed` fanout to
   * subscribers that opted in via `subscriptions/listen`.
   * @param capability_key Server capability key associated with the changed
   * surface, such as `CppMcp::kCapabilityTools`.
   * @param method JSON-RPC notification method.
   * @param params_jsonObj JSON-RPC params object.
   */
  void broadcastNotification(const std::string &capability_key,
                             const std::string &method,
                             const std::string &params_jsonObj = "{}");

  /**
   * @brief Emits `notifications/resources/updated` to matching subscription
   * streams.
   * @param uri Updated resource URI.
   * @return True if at least one subscriber received the notification.
   */
  bool notifyResourceUpdated(const std::string &uri);

  /**
   * @brief Emits `notifications/tasks` to matching subscription streams.
   * @param task_id Owning task id.
   * @param principal_key Task owner principal. Must match the subscriber
   * principal.
   * @param task_jsonObj Full DetailedTask JSON.
   * @return True if at least one subscriber received the notification.
   */
  bool notifyTaskUpdated(const std::string &task_id,
                         const std::string &principal_key,
                         const std::string &task_jsonObj);

  // ---------------------------------------------------------------------
  // Handler runtime APIs (stateless)
  // ---------------------------------------------------------------------
  // Per-request client capability views moved to RequestContext member methods
  // (ctx.clientSupportsSampling(), etc.).

  /** @brief Routes an MCP cancellation notification to interested handlers.
   * @param request_id JSON-RPC request id to cancel. */
  void onNotificationCancelCall(const CppMcp::RequestId &request_id);

  /**
   * @brief Sends `notifications/progress` after internal monotonic validation.
   * @param stream_key Request id whose response stream carries progress.
   * @param progress_token Token supplied by the client in request `_meta`.
   * @param progress New progress value.
   * @param total Optional total value; zero omits it.
   * @param message Optional human-readable progress message.
   * @return False if the token is invalid/inactive or the value did not
   * increase.
   */
  bool sendProgressNotification(const std::string &stream_key,
                                const CppMcp::ProgressToken &progress_token,
                                double progress, double total = 0.0,
                                const std::string &message = "");

  /**
   * @brief Emits a `notifications/message` log notification on the request's
   * own response stream, gated by the per-request log level (SEP-2577).
   *
   * The client opts in to logs by setting
   * `_meta.io.modelcontextprotocol/logLevel` on the request. If the request did
   * not set a level, the server MUST NOT send any log notifications for it, so
   * this is a no-op. If a level was set, the message is sent only when its
   * severity is at least as severe as the requested level (e.g. a request
   * asking for `warning` receives `warning`, `error`, ... but not
   * `info`/`debug`). Deprecated but retained per SEP-2577.
   * @param ctx The current request context (carries the opt-in log level and
   * the response-stream key).
   * @param level Severity of this message (one of the MCP LoggingLevel values).
   * @param logger Optional logger name.
   * @param data_jsonval JSON-serializable payload for the message.
   * @return True if a notification was emitted; false when suppressed.
   */
  bool sendLogMessage(const RequestContext &ctx, CppMcp::LogLevel level,
                      const std::string &logger,
                      const std::string &data_jsonval);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
