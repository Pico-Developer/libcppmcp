// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"
#include "server/Transport/MCPOAuth.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace CppMcpServer {

class ServerRuntime;

/**
 * @brief Abstract base class for MCP transport mechanisms.
 *
 * Defines the interface for sending and receiving JSON-RPC messages between
 * the MCP server and clients.
 *
 * Thread-safety:
 * - `sendMessage()` may be called concurrently from multiple threads (e.g.
 * request handler threads, tool threads, or notification emitters).
 * Implementations must synchronize any shared state they touch.
 *
 * The transport's bound handlers and shared implementation state live behind an
 * opaque PIMPL
 * (`Impl`) so the public base layout stays independent of internal
 * collaborators.
 */
class Transport {
 public:
  /**
   * @brief Callback type for handling incoming JSON-RPC messages.
   *
   * Stateless model (SEP-2575): there is no session id. The full request
   * (including per-request `_meta`) is the sole input; the handler returns the
   * JSON-RPC response, or `std::nullopt` for notifications/no-response.
   */
  using MessageHandler = std::function<std::optional<std::string>(
      std::string_view request_jsonObj)>;

  /**
   * @brief What a transport should do after the shared admission pipeline runs.
   */
  enum class AdmitAction : std::uint8_t {
    /** Authn/authz/preflight/rate-limit rejected the message. */
    Reject,
    /** Dispatch as a notification/no-response (no reply expected). */
    DispatchNoResponse,
    /** Dispatch as a request that expects a response. */
    DispatchExpectResponse,
  };

  /**
   * @brief Outcome of {@link admitRequest}: the (principal/scope-stamped)
   * request to dispatch and how, plus any denial to render on rejection.
   *
   * On `Reject`, `denial` holds a JSON-RPC error response when the message had
   * an id (and thus warrants a reply); `denial_is_auth` distinguishes an
   * authentication/authorization denial (which HTTP renders as a 401/403 with a
   * `WWW-Authenticate` challenge) from a protocol/rate-limit denial. For
   * transports that only emit JSON-RPC bodies (stdio), `denial` is sufficient.
   */
  struct AdmitOutcome {
    /** Admission action selected by the shared pipeline. */
    AdmitAction action = AdmitAction::Reject;
    /** Serialized request with the authenticated principal + scopes stamped. */
    std::optional<std::string> request_jsonObj;
    /** Stream key (request id) for id-bearing requests; empty otherwise. */
    std::string stream_key;
    /** Whether the original item had a JSON-RPC id and expects a response. */
    bool wants_response = false;
    /** Serialized JSON-RPC error, absent when no reply is due. */
    std::optional<std::string> denial_jsonObj;
    /** True when the denial came from authn/authz (carries http_status etc.).
     */
    bool denial_is_auth = false;
    /** HTTP status for authentication/authorization denial rendering. */
    int http_status = 0;
    /** Human-readable authentication/authorization denial reason. */
    std::string message;
    /** Optional `WWW-Authenticate` challenge for HTTP denial rendering. */
    std::string www_authenticate;
  };

  /**
   * @brief Runtime services installed once by `MCPServer`.
   */
  struct Binding {
    /** Transport-independent request dispatcher. */
    MessageHandler messageHandler;
    /** Authentication policy invoked during admission. */
    CppMcpServer::CustomAuthenticationCallback authentication;
    /** Authorization policy invoked after trusted principal stamping. */
    CppMcpServer::CustomAuthorizationCallback authorization;
    /** Private server services needed by concrete transports. */
    ServerRuntime *serverRuntime = nullptr;
    /** RFC 9728 metadata document, absent when OAuth is disabled. */
    std::optional<std::string> protectedResourceMetadata_jsonObj;
    /** Configured protected-resource metadata URL. */
    std::string resourceMetadataUrl;
  };

  /** @brief Constructs an unbound transport with a live request executor. */
  Transport();
  /** @brief Stops asynchronous work and releases transport implementation
   * state. */
  virtual ~Transport();

  /**
   * @brief Installs the server runtime binding.
   * @param binding Handler, policies, owner, and protected-resource metadata.
   */
  void bind(Binding binding);

  /**
   * @brief Removes the server runtime binding during server teardown.
   *
   * Custom transports may outlive the `MCPServer` that used them. After this
   * call, inbound messages must not dispatch through prior callbacks.
   */
  void unbind();

  /**
   * @brief Stops accepting new asynchronous work and waits for workers.
   *
   * `MCPServer` calls this before destroying handlers that bound callbacks may
   * still be using. The operation is idempotent. A concrete transport
   * destructor must call it before destroying state that `sendMessage()` may
   * access if application code can destroy that transport without first
   * calling `stop()`.
   */
  void shutdownAndWait();

  /**
   * @brief Reports whether the caller is a transport request worker.
   *
   * `MCPServer` uses this to reject self-joining shutdown before teardown
   * begins. Application code normally does not need this control query.
   * @return True when called by a request-pool worker.
   */
  bool ownsCurrentRequestWorker() const;

  /**
   * @brief Sends a JSON-RPC message to the client on a stream.
   *
   * `message_jsonObj` may be a JSON-RPC response (has an `id`) or a
   * server-initiated notification (no `id`). `stream_key` identifies the
   * target stream: a request id for inline response-stream messages (progress,
   * MRTR) or a `subscriptions/listen` subscription id for out-of-band
   * notifications.
   * @param stream_key Stream identifier (request id or subscription id). The
   * view remains valid only until this call returns.
   * @param message_jsonObj Complete serialized JSON-RPC message. The view
   * remains valid only until this call returns; implementations that queue it
   * must copy it.
   * @return True when the message was accepted for transport delivery.
   */
  virtual bool sendMessage(std::string_view stream_key,
                           std::string_view message_jsonObj) = 0;

  /**
   * @brief Closes a transport stream after any final message has been sent.
   *
   * Streamable HTTP transports use this to end a long-lived SSE response.
   * Single-channel transports such as stdio may ignore it.
   * @param stream_key Request or subscription stream identifier.
   */
  virtual void closeStream(std::string_view stream_key);

  /**
   * @brief Starts the transport event loop.
   *
   * This method typically blocks the current thread, listening for incoming
   * messages.
   */
  virtual void start() = 0;

  /**
   * @brief Requests terminal transport shutdown and unblocks `start()`.
   *
   * This method is idempotent and may be called from a thread other than the
   * one running `start()`. It must stop accepting new inbound work and return
   * only after the transport event loop has been asked to exit and
   * already-admitted request workers have drained.
   *
   * If concrete I/O shutdown throws, admitted workers are still drained before
   * the exception is rethrown.
   */
  void stop();

 protected:
  /**
   * @brief Executes a request asynchronously on a tracked worker thread.
   *
   * Uses the transport's bounded request pool. If the bound handler returns
   * `std::nullopt`, `handleNoResponse()` receives the original request.
   * @param request_jsonObj Admitted serialized JSON-RPC request.
   * @return True when the worker pool accepted the request.
   */
  bool executeRequestAsync(std::string request_jsonObj);

  /**
   * @brief Access the bound message handler (server transports invoke it on
   * inbound messages).
   * @return Copy of the current handler, or an empty callable when unbound.
   */
  MessageHandler messageHandler() const;

  /**
   * @brief Returns the configured protected resource metadata document.
   * @return Metadata document, or nullopt when OAuth metadata is disabled.
   */
  std::optional<std::string> protectedResourceMetadataJsonObj() const;

  /**
   * @brief Returns the URL path at which the protected resource metadata is
   * served (the path component of `resource_metadata_url`), e.g.
   * `/.well-known/oauth-protected-resource/server/mcp`. Empty when OAuth
   * metadata serving is disabled or no URL was configured.
   * @return URL path or an empty string.
   */
  std::string protectedResourceMetadataPath() const;

  /**
   * @brief Whether an authentication callback is currently configured.
   * @return True when authentication is configured.
   */
  bool hasAuthenticationCallback() const;

  /**
   * @brief Whether an authorization callback is currently configured.
   * @return True when authorization is configured.
   */
  bool hasAuthorizationCallback() const;

  /**
   * @brief Invoke the configured authentication callback, or allow when none is
   * configured.
   * @param context Transport request context.
   * @return Authentication decision.
   */
  CppMcpServer::AuthenticationResult authenticate(
      const CppMcpServer::AuthContext &context) const;

  /**
   * @brief Invoke the configured authorization callback, or allow when none is
   * configured.
   * @param context Trusted transport request context.
   * @param authentication Successful authentication result.
   * @return Authorization decision.
   */
  CppMcpServer::AuthorizationResult authorize(
      const CppMcpServer::AuthContext &context,
      const CppMcpServer::AuthenticationResult &authentication) const;

  /**
   * @brief Returns the bound internal server runtime.
   * @return Runtime pointer, or nullptr when unbound.
   */
  ServerRuntime *serverRuntime() const;

  /**
   * @brief Applies the server-owned rate limiter to one inbound JSON-RPC item.
   * @param transport_name Rate-limiter transport tag.
   * @param item_jsonObj Serialized request or notification.
   * @param denial_response_jsonObj Receives a JSON-RPC denial for id-bearing
   * requests.
   * @return True when the item is admitted; false when it should be denied.
   */
  bool checkRateLimitAdmission(
      const std::string &transport_name, const std::string &item_jsonObj,
      std::optional<std::string> &denial_response_jsonObj) const;

  /**
   * @brief Runs the shared inbound-message admission pipeline: authenticate ->
   * stamp principal/scopes -> preflight (shape) -> authorize -> rate-limit.
   *
   * Both transports share this exact sequence; only how they build the
   * `AuthContext` and render the outcome differs. The caller supplies a factory
   * that builds the transport's `AuthContext` for a given request body, so this
   * method stays transport-agnostic. Returns an {@link AdmitOutcome} the caller
   * renders (send the request onward, or emit the denial in its own wire form).
   *
   * @param transport_name Rate-limiter transport tag ("http"/"stdio").
   * @param request_jsonObj Complete serialized JSON-RPC message. The view
   * remains valid only until this call returns.
   * @param make_auth_context Builds an AuthContext for a request body; called
   * with the pre-stamp body for authentication and the stamped body for
   * authorization. Its view remains valid only for the callback invocation.
   * @return Admission action, stamped request, and optional denial details.
   */
  AdmitOutcome admitRequest(
      const std::string &transport_name, std::string_view request_jsonObj,
      const std::function<CppMcpServer::AuthContext(std::string_view)>
          &make_auth_context) const;

  /**
   * @brief Handles an asynchronously dispatched item that produced no response.
   * @param request_jsonObj Original admitted serialized JSON-RPC item.
   *
   * The default implementation is a no-op. Concrete transports may override
   * this when their wire protocol needs explicit no-response completion.
   */
  virtual void handleNoResponse(std::string_view request_jsonObj);

  /**
   * @brief Requests concrete transport I/O shutdown.
   *
   * Built-in transports override this to unblock their event loops. The base
   * implementation is a no-op for custom transports that have no blocking I/O.
   */
  virtual void requestStop();

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
