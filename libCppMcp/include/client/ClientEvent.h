// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <cstdint>
#include <functional>
#include <string>

/**
 * @namespace CppMcpClient
 * @brief Asynchronous MCP client API, transports, events, and event helpers.
 */
namespace CppMcpClient {

class MCPClient;

/**
 * @brief Opaque identifier for one logical client request.
 *
 * Zero means no request was accepted. Nonzero handles remain unique for the
 * lifetime of an `MCPClient`, including across stop/start cycles.
 */
using RequestHandle = std::uint64_t;

/**
 * @brief Opaque identifier for one pending MRTR input request.
 *
 * Zero means no input request is pending.
 */
using InputHandle = std::uint64_t;

/** @brief Events emitted by `MCPClient`. */
enum class ClientEventType : std::uint8_t {
  /** A fresh client run started successfully. */
  Started,
  /** The active run stopped and all earlier callbacks have drained. */
  Stopped,
  /** Transport startup, I/O, framing, or shutdown failed. */
  TransportError,
  /** A finite request completed with a valid MCP result. */
  RequestCompleted,
  /** A request ended with a server JSON-RPC error or local protocol failure. */
  RequestFailed,
  /** A logical request exceeded its configured timeout. */
  RequestTimedOut,
  /** A logical request or subscription was cancelled. */
  RequestCancelled,
  /** A `server/discover` request completed successfully. */
  Discovery,
  /** The server emitted `notifications/tools/list_changed`. */
  ToolsListChanged,
  /** The server emitted `notifications/prompts/list_changed`. */
  PromptsListChanged,
  /** The server emitted `notifications/resources/list_changed`. */
  ResourcesListChanged,
  /** The server emitted `notifications/resources/updated`. */
  ResourceUpdated,
  /** The server emitted request-scoped `notifications/progress`. */
  Progress,
  /** The server emitted request-scoped `notifications/message`. */
  LogMessage,
  /** The server emitted `notifications/tasks` on a subscription. */
  TaskUpdated,
  /** A structurally valid notification has no dedicated event type. */
  GenericNotification,
  /** A `subscriptions/listen` acknowledgement was received. */
  SubscriptionStarted,
  /** Inline MRTR requires a `sampling/createMessage` response. */
  SamplingRequest,
  /** Inline MRTR requires an `elicitation/create` response. */
  ElicitationRequest,
  /** Inline MRTR requires a `roots/list` response. */
  RootsRequest,
  /** Inline MRTR requires a valid extension-defined response. */
  CustomRequest,
};

/**
 * @brief One asynchronous event delivered by `MCPClient`.
 *
 * `userData` is copied from the originating request. The library never owns,
 * dereferences, or frees it.
 */
struct ClientEvent {
  /** Event category that determines the expected method and payload shape. */
  ClientEventType type = ClientEventType::GenericNotification;
  /** Originating logical request, or zero for uncorrelated/lifecycle events. */
  RequestHandle requestHandle = 0;
  /** Pending MRTR input handle, or zero for non-input events. */
  InputHandle inputHandle = 0;
  /** Opaque pointer supplied with the originating request; never dereferenced.
   */
  void *userData = nullptr;
  /** Original request method or inbound notification/input-request method. */
  std::string method;
  /**
   * Complete serialized event payload.
   *
   * Terminal request events carry a complete JSON-RPC response or local error;
   * notification events carry notification params; MRTR input events carry
   * `key`, `request`, and optional `requestState`. Parse `data_jsonval` with
   * any JSON library when no typed helper covers the event.
   */
  std::string data_jsonval = "null";
};

/**
 * @brief Application callback invoked for every emitted client event.
 *
 * Callbacks may execute concurrently on multiple client-owned event threads.
 */
using EventCallback =
    std::function<void(MCPClient &client, const ClientEvent &event)>;

}  // namespace CppMcpClient
