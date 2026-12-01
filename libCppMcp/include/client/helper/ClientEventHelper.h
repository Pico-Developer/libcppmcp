// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <cstdint>
#include <optional>
#include <string>

namespace CppMcpClient {

/**
 * @brief Common extraction helpers for every `ClientEvent`.
 *
 * These helpers are optional conveniences. They never modify the event and
 * return empty values when the event does not contain the requested shape.
 */
namespace ClientEventHelper {
/**
 * @brief Reports whether the event completes a logical request.
 * @param event Event to inspect.
 * @return True for completion, failure, timeout, cancellation, or discovery.
 */
bool isTerminal(const ClientEvent &event);

/**
 * @brief Reports whether the event is a successful terminal response.
 * @param event Event to inspect.
 * @return True for `RequestCompleted` or `Discovery`.
 */
bool isSuccess(const ClientEvent &event);

/**
 * @brief Reports whether the event is a failed terminal response.
 * @param event Event to inspect.
 * @return True for failure, timeout, or cancellation.
 */
bool isFailure(const ClientEvent &event);

/**
 * @brief Returns the complete serialized JSON-RPC response when present.
 * @param event Event to inspect.
 * @return Owned serialized response object, or nullopt.
 */
std::optional<std::string> responseJsonObj(const ClientEvent &event);

/**
 * @brief Returns the serialized JSON-RPC result object when present.
 * @param event Event to inspect.
 * @return Owned serialized result object, or nullopt.
 */
std::optional<std::string> resultJsonObj(const ClientEvent &event);

/**
 * @brief Returns the typed JSON-RPC error when present.
 * @param event Event to inspect.
 * @return Owned error value, or nullopt.
 */
std::optional<CppMcp::JsonRpcError> error(const ClientEvent &event);

/**
 * @brief Extracts an integer JSON-RPC error code.
 * @param event Event to inspect.
 * @return Error code, or nullopt.
 */
std::optional<std::int64_t> errorCode(const ClientEvent &event);

/**
 * @brief Extracts a server or local client error message.
 * @param event Event to inspect.
 * @return Error message, or nullopt.
 */
std::optional<std::string> errorMessage(const ClientEvent &event);

/**
 * @brief Extracts the MCP `resultType` discriminator.
 * @param event Event to inspect.
 * @return Result type, or nullopt.
 */
std::optional<std::string> resultType(const ClientEvent &event);

/**
 * @brief Extracts a paginated result's next cursor.
 * @param event Event to inspect.
 * @return Opaque cursor, or nullopt.
 */
std::optional<std::string> nextCursor(const ClientEvent &event);

/**
 * @brief Extracts a cacheable result's TTL in milliseconds.
 * @param event Event to inspect.
 * @return Nonnegative TTL, or nullopt.
 */
std::optional<std::int64_t> ttlMs(const ClientEvent &event);

/**
 * @brief Extracts a cacheable result's cache scope.
 * @param event Event to inspect.
 * @return `public` or `private`, or nullopt.
 */
std::optional<std::string> cacheScope(const ClientEvent &event);
}  // namespace ClientEventHelper

}  // namespace CppMcpClient
