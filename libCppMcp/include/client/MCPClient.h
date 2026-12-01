// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"
#include "common/MCPDefines.h"
#include "common/MCPTypes.h"
#include "common/MRTR.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace CppMcpClient {

class Transport;

/**
 * @brief Immutable configuration supplied when constructing an MCP client.
 *
 * The same configuration is reused for every start/stop run. Built-in
 * transports are recreated for each run. A custom transport instance must
 * itself support clean stop/start reuse.
 */
struct ClientCreateInfo {
  /**
   * Client implementation metadata reported in every request's `clientInfo`.
   *
   * Empty `name` and `version` values use the library defaults. Optional
   * website and icon values are validated during construction.
   */
  CppMcp::Implementation implementation;

  /** Transport implementation selected for each client run. */
  CppMcp::TransportKind transportKind = CppMcp::TransportKind::StreamableHttp;

  /**
   * MCP endpoint URL required by `StreamableHttp`.
   */
  std::string serverUrl;

  /** Executable followed by arguments, required by `Stdio`. */
  std::vector<std::string> command;

  /**
   * Application transport required by `Custom`.
   *
   * The client retains shared ownership. Its `start()` and `stop()` must obey
   * the restart and quiescence contract documented by `Transport`.
   */
  std::shared_ptr<Transport> customTransport = nullptr;

  /**
   * Per-request MCP client capabilities.
   *
   * Known capabilities include `roots`, `sampling`, and `elicitation`.
   * Extension support belongs in `capabilities.extensions`; each setting is
   * one serialized JSON object string.
   */
  CppMcp::ClientCapabilities capabilities;

  /**
   * MCP protocol version sent in request `_meta` and HTTP routing headers.
   *
   * An empty value falls back to `CppMcp::kDefaultMcpProtocolVersion`.
   */
  std::string protocolVersion = CppMcp::kDefaultMcpProtocolVersion;

  /**
   * Event callback fixed for the lifetime of the client.
   *
   * An empty callback is allowed; client work still runs but no events are
   * delivered to the application.
   */
  EventCallback eventCallback;

  /** Worker count for finite requests and outgoing notifications (1 to 256). */
  std::size_t requestThreadCount = 4;

  /** Worker count reserved for long-lived subscription requests (1 to 256). */
  std::size_t subscriptionThreadCount = 2;

  /** Worker count used to invoke application event callbacks (1 to 256). */
  std::size_t eventThreadCount = 4;

  /**
   * Default logical request timeout in seconds.
   *
   * A nonpositive or non-finite value uses
   * `CppMcp::kDefaultRequestTimeoutSeconds`.
   */
  double requestTimeoutSeconds = CppMcp::kDefaultRequestTimeoutSeconds;
};

/**
 * @brief Non-blocking, event-driven MCP client.
 *
 * Calls return a `RequestHandle` immediately. Responses, failures,
 * notifications, progress, and MRTR input requests are delivered through the
 * callback configured in `ClientCreateInfo`.
 *
 * Callbacks may execute concurrently on several MCPClient-owned threads.
 * MCPClient never invokes the callback while holding internal state locks.
 * Application callback state must therefore be thread-safe.
 */
class MCPClient {
 public:
  /**
   * @brief Constructs a stopped client from immutable configuration.
   * @param info Identity, capabilities, transport, callback, and worker config.
   *
   * Transport resources are created by `start()`, not by this constructor.
   * Empty client identity values use library defaults. Worker counts must each
   * be between 1 and 256. An empty protocol version uses the library default;
   * a non-empty value must be supported. Capability values must use the
   * schema-defined object shapes.
   * @throws std::invalid_argument When worker counts, protocol version, or
   * capability shapes are invalid.
   */
  explicit MCPClient(ClientCreateInfo info);

  /**
   * @brief Stops any active run and destroys the client.
   *
   * Destroy the client from an application control thread, not from one of its
   * request, subscription, or event workers.
   */
  ~MCPClient();

  /**
   * @brief Starts a fresh client run.
   *
   * Calling this while already started is a no-op. After `stop()` returns,
   * `start()` creates fresh worker executors and built-in transport state.
   * If transport startup returns false or throws, the client returns to the
   * stopped state, delivers a `TransportError` event, and does not rethrow the
   * transport failure.
   *
   * @throws std::invalid_argument When the selected transport is missing its
   * required `serverUrl`, `command`, or `customTransport`.
   * @throws std::logic_error if called from this client's request,
   * subscription, or event worker.
   */
  void start();
  /**
   * @brief Stops the current run and drains its callbacks and transport work.
   *
   * Pending requests receive `RequestCancelled`. No callback from the stopped
   * run executes after this method returns. A later `start()` begins a fresh
   * run with the immutable `ClientCreateInfo`.
   * @throws std::logic_error if called from this client's request,
   * subscription, or event worker.
   */
  void stop();

  /**
   * @brief Sends any MCP or extension request asynchronously.
   * @param method JSON-RPC method name. Empty methods are rejected.
   * @param params_jsonObj Object-valued method parameters before request
   * `_meta` is injected.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Nonzero logical request handle, or zero while stopped/invalid.
   */
  RequestHandle call(const std::string &method,
                     const std::string &params_jsonObj = "{}",
                     void *user_data = nullptr, double timeout_seconds = 0.0);

  /**
   * @brief Sends a fire-and-forget JSON-RPC notification asynchronously.
   * @param method Notification method. Empty methods are ignored.
   * @param params_jsonObj Object-valued notification params before request
   * `_meta` is injected.
   *
   * Notifications submitted while stopped, with an empty method, or with
   * non-object params are ignored.
   */
  void notify(const std::string &method,
              const std::string &params_jsonObj = "{}");

  /**
   * @brief Cancels an active logical request.
   * @param request_handle Handle returned by a request method.
   * @return True when an active request was cancelled; false for zero, stale,
   * prior-run, or already-terminal handles.
   */
  bool cancel(RequestHandle request_handle);

  /**
   * @brief Supplies a typed canonical or extension-defined MRTR response.
   * @param input_handle Input handle from an MRTR event.
   * @param response Sampling, elicitation, roots, or custom response matching
   * the pending input request.
   * @return True when the pending input accepted the response.
   */
  bool provideInput(InputHandle input_handle,
                    const CppMcp::InputResponse &response);

  /**
   * @brief Rejects a pending MRTR input request and fails its logical request.
   * @param input_handle Input handle from an MRTR event.
   * @param error_jsonval Application-defined error payload delivered with
   * `RequestFailed`.
   * @return True when the pending input was rejected.
   */
  bool rejectInput(InputHandle input_handle, const std::string &error_jsonval);

  /**
   * @brief Requests `server/discover`.
   * @param user_data Opaque pointer copied into the `Discovery` event.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped.
   */
  RequestHandle discover(void *user_data = nullptr,
                         double timeout_seconds = 0.0);

  /**
   * @brief Requests `tools/list`.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped.
   */
  RequestHandle listTools(void *user_data = nullptr,
                          double timeout_seconds = 0.0);

  /**
   * @brief Requests `tools/call`.
   * @param name Registered tool name.
   * @param arguments_jsonObj Tool arguments validated by the server.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when `name` is empty or
   * `arguments_jsonObj` does not contain a valid serialized JSON object.
   */
  RequestHandle callTool(const std::string &name,
                         const std::string &arguments_jsonObj = "{}",
                         void *user_data = nullptr,
                         double timeout_seconds = 0.0);

  /**
   * @brief Requests `resources/list`.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped.
   */
  RequestHandle listResources(void *user_data = nullptr,
                              double timeout_seconds = 0.0);

  /**
   * @brief Requests `resources/read`.
   * @param uri Resource URI to read.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when `uri` is not a valid
   * absolute URI.
   */
  RequestHandle readResource(const std::string &uri, void *user_data = nullptr,
                             double timeout_seconds = 0.0);

  /**
   * @brief Requests `resources/templates/list`.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped.
   */
  RequestHandle listResourceTemplates(void *user_data = nullptr,
                                      double timeout_seconds = 0.0);

  /**
   * @brief Requests `prompts/list`.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped.
   */
  RequestHandle listPrompts(void *user_data = nullptr,
                            double timeout_seconds = 0.0);

  /**
   * @brief Requests `prompts/get`.
   * @param name Registered prompt name.
   * @param arguments Prompt argument values.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when `name` is empty.
   */
  RequestHandle getPrompt(
      const std::string &name,
      const std::map<std::string, std::string> &arguments = {},
      void *user_data = nullptr, double timeout_seconds = 0.0);

  /**
   * @brief Requests `completion/complete`.
   * @param reference MCP prompt or resource-template reference object.
   * @param argument_name Argument whose value is being completed.
   * @param argument_value Current partial argument value.
   * @param context_arguments Other argument values available as context.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when the reference,
   * Resource Template URI, or argument name is invalid.
   */
  RequestHandle complete(
      const CppMcp::CompletionReference &reference,
      const std::string &argument_name, const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments = {},
      void *user_data = nullptr, double timeout_seconds = 0.0);

  /**
   * @brief Opens a long-lived notification subscription.
   *
   * `notification_filter` is the contents of the MCP
   * `params.notifications` object; this helper adds the required
   * `notifications` wrapper. The first event is `SubscriptionStarted` and its
   * data contains the server's accepted filter.
   * @param notification_filter Requested notification categories and filters.
   * @param user_data Opaque pointer copied into subscription events.
   * @param timeout_seconds Time allowed to establish the subscription and
   * receive its acknowledgement. After `SubscriptionStarted`, an idle stream
   * remains active until cancellation, graceful completion, transport failure,
   * or `stop()`.
   * @return Long-lived request handle, or zero while stopped or when an
   * extension filter contains malformed serialized JSON.
   */
  RequestHandle listen(const CppMcp::SubscriptionFilter &notification_filter,
                       void *user_data = nullptr, double timeout_seconds = 0.0);

  /**
   * @brief Requests `tasks/get` from the tasks extension.
   * @param task_id Server-issued task identifier.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when `task_id` is empty.
   */
  RequestHandle getTask(const std::string &task_id, void *user_data = nullptr,
                        double timeout_seconds = 0.0);

  /**
   * @brief Requests `tasks/update` with one or more input responses.
   * @param task_id Server-issued task identifier.
   * @param input_responses Map keyed by outstanding task input-request keys.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped, when `task_id` or a response
   * key is empty, or when a response cannot be serialized.
   */
  RequestHandle updateTask(
      const std::string &task_id,
      const std::map<std::string, CppMcp::InputResponse> &input_responses,
      void *user_data = nullptr, double timeout_seconds = 0.0);

  /**
   * @brief Requests `tasks/cancel`.
   * @param task_id Server-issued task identifier.
   * @param user_data Opaque pointer copied into correlated events.
   * @param timeout_seconds Per-request timeout; nonpositive or non-finite uses
   * the default.
   * @return Request handle, or zero while stopped or when `task_id` is empty.
   */
  RequestHandle cancelTask(const std::string &task_id,
                           void *user_data = nullptr,
                           double timeout_seconds = 0.0);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpClient
