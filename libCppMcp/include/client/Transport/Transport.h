// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Abstract base class for MCP client transport mechanisms.
 *
 * The transport is responsible for:
 * - delivering inbound JSON-RPC responses and notifications
 * - sending outbound JSON-RPC requests, notifications, and MRTR retries
 *
 * Implementations may receive concurrent `sendMessage()` and
 * `cancelRequest()` calls. They must synchronize their mutable I/O state.
 */
class Transport {
 public:
  /**
   * @brief Result of one outbound transport operation.
   */
  enum class SendResult : std::uint8_t {
    /** The message was accepted and no response stream closed synchronously. */
    Accepted,
    /** A synchronous response stream closed after delivering its messages. */
    StreamClosed,
    /** The message could not be sent. */
    Failed,
  };

  /**
   * @brief Callback invoked for every inbound JSON-RPC message from the MCP
   * server.
   * @param message_jsonObj Complete serialized JSON-RPC object received from
   * the server. The view remains valid only for the duration of the callback.
   * @param request_id Originating request id when the transport has that
   * context, otherwise nullopt.
   */
  using MessageHandler =
      std::function<void(std::string_view message_jsonObj,
                         const std::optional<CppMcp::RequestId> &request_id)>;

  /**
   * @brief Constructs an unbound client transport.
   *
   * The handler is installed later by `MCPClient`.
   */
  Transport();

  /**
   * @brief Destroys the transport after subclasses have stopped I/O.
   *
   * A derived destructor must stop its own threads and network/process I/O
   * before this base destructor runs.
   */
  virtual ~Transport();

  /**
   * @brief Installs the MCP client message dispatcher.
   * @param handler Callback that receives serialized JSON-RPC messages.
   *
   * Passing an empty handler detaches delivery. Implementations should call
   * the protected `dispatchMessage()` helper rather than storing a second
   * handler.
   */
  void setMessageHandler(MessageHandler handler);

  /**
   * @brief Starts background I/O needed for MCP message exchange.
   *
   * A transport supplied through `TransportKind::Custom` must support a
   * new `start()` after a completed `stop()`. Each new start must behave as a
   * fresh run with no callbacks or I/O left over from the previous run.
   * @return True when the transport is ready to send messages; false when
   * startup failed without throwing.
   * @throws Implementations may throw on process launch, connection, or thread
   * startup failure.
   */
  virtual bool start() = 0;

  /**
   * @brief Stops background I/O and releases transport resources.
   *
   * This method must not return until prior-run I/O can no longer deliver an
   * inbound message through the installed handler.
   *
   * Calling `stop()` when already stopped must be safe.
   */
  virtual void stop() = 0;

  /**
   * @brief Cancels transport work associated with a JSON-RPC request id.
   * @param request_id JSON-RPC id currently used by the wire request.
   * @return True when the transport accepted native cancellation and
   * `MCPClient` must not send `notifications/cancelled`. A transport may return
   * true before I/O starts when it records the id and will reject that pending
   * send. False asks `MCPClient` to use the stdio-style notification fallback.
   */
  virtual bool cancelRequest(const CppMcp::RequestId &request_id);

  /**
   * @brief Sends one JSON-RPC request or notification to the remote server.
   * @param message_jsonObj Complete serialized JSON-RPC request or
   * notification. The view remains valid only until this call returns;
   * implementations that retain or queue the message must copy it.
   * @return Whether the operation was accepted, failed, or closed its response
   * stream after delivering all available messages.
   * @throws Implementations may throw on write or transport failure.
   */
  virtual SendResult sendMessage(std::string_view message_jsonObj) = 0;

  /**
   * @brief Supplies the latest Tool definitions for transport-specific routing.
   *
   * Streamable HTTP uses Tool schemas to emit SEP-2243 `Mcp-Param-*` headers.
   * Other transports may ignore this update.
   * @param tools Complete typed Tool definitions.
   */
  virtual void updateToolDefinitions(
      const std::vector<CppMcp::ToolDefinition> &tools);

 protected:
  /**
   * @brief Delivers one serialized inbound message to the installed handler.
   * @param message_jsonObj Complete serialized JSON-RPC object. The view
   * remains valid only for this call.
   * @param request_id Originating request id when known, otherwise nullopt.
   *
   * This method is thread-safe and silently drops the message when no handler
   * is installed.
   */
  void dispatchMessage(
      std::string_view message_jsonObj,
      const std::optional<CppMcp::RequestId> &request_id = std::nullopt) const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpClient
