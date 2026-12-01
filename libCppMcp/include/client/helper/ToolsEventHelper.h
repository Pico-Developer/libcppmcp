// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for Tool list and Tool call events.
 */
namespace ToolsEventHelper {
/**
 * @brief Reports whether the event is a successful `tools/list` response.
 * @param event Event to inspect.
 * @return True when `result.tools` is an array.
 */
bool isListResult(const ClientEvent &event);

/**
 * @brief Reports whether the event is a successful `tools/call` response.
 * @param event Event to inspect.
 * @return True when the method is `tools/call` and result is an object.
 */
bool isCallResult(const ClientEvent &event);

/**
 * @brief Parses a complete typed Tool list result.
 * @param event Successful `tools/list` event.
 * @return Owned list result, or nullopt when malformed.
 */
std::optional<CppMcp::ListToolsResult> listResult(const ClientEvent &event);

/**
 * @brief Extracts Tool names from `tools/list`.
 * @param event Successful `tools/list` event.
 * @return Tool names in wire order, or empty when the result is malformed.
 */
std::vector<std::string> names(const ClientEvent &event);

/**
 * @brief Finds a Tool definition by exact name.
 * @param event Successful `tools/list` event.
 * @param name Tool name.
 * @return Owned Tool definition, or nullopt.
 */
std::optional<CppMcp::ToolDefinition> find(const ClientEvent &event,
                                           const std::string &name);

/**
 * @brief Returns a Tool call's unstructured content array.
 * @param event Successful `tools/call` event.
 * @return Owned typed Tool result, or nullopt when malformed.
 */
std::optional<CppMcp::CallToolResult> callResult(const ClientEvent &event);

/**
 * @brief Reports whether a Tool call completed with an in-band Tool error.
 * @param event Successful `tools/call` event.
 * @return `result.isError`, defaulting to false.
 */
bool isToolError(const ClientEvent &event);

/**
 * @brief Extracts text from text content blocks.
 * @param event Successful `tools/call` event.
 * @return Text values in wire order; non-text blocks are skipped.
 */
std::vector<std::string> textContent(const ClientEvent &event);
}  // namespace ToolsEventHelper

}  // namespace CppMcpClient
