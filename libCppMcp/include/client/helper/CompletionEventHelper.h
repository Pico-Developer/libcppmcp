// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for `completion/complete` events.
 */
namespace CompletionEventHelper {
/**
 * @brief Parses the typed completion result.
 * @param event Successful Completion event.
 * @return Owned completion result, or nullopt when malformed.
 */
std::optional<CppMcp::CompletionResult> result(const ClientEvent &event);

/**
 * @brief Extracts completion values.
 * @param event Successful Completion event.
 * @return Suggested values in wire order, or empty when the result is
 * malformed.
 */
std::vector<std::string> values(const ClientEvent &event);

/**
 * @brief Extracts the optional total number of suggestions.
 * @param event Successful Completion event.
 * @return Total, or nullopt.
 */
std::optional<std::int64_t> total(const ClientEvent &event);

/**
 * @brief Reports whether additional completion values are available.
 * @param event Successful Completion event.
 * @return `hasMore`, defaulting to false.
 */
bool hasMore(const ClientEvent &event);
}  // namespace CompletionEventHelper

}  // namespace CppMcpClient
