// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for Prompt list and Prompt result events.
 */
namespace PromptsEventHelper {
/**
 * @brief Returns the Prompt definition array.
 * @param event Successful `prompts/list` event.
 * @return Owned typed list result, or nullopt when malformed.
 */
std::optional<CppMcp::ListPromptsResult> listResult(const ClientEvent &event);

/**
 * @brief Extracts Prompt names from `prompts/list`.
 * @param event Successful Prompt list event.
 * @return Prompt names in wire order, or empty when the result is malformed.
 */
std::vector<std::string> names(const ClientEvent &event);

/**
 * @brief Finds a Prompt definition by exact name.
 * @param event Successful Prompt list event.
 * @param name Prompt name.
 * @return Owned Prompt definition, or nullopt.
 */
std::optional<CppMcp::PromptDefinition> find(const ClientEvent &event,
                                             const std::string &name);

/**
 * @brief Returns the Prompt message array.
 * @param event Successful `prompts/get` event.
 * @return Owned typed Prompt result, or nullopt when malformed.
 */
std::optional<CppMcp::GetPromptResult> promptResult(const ClientEvent &event);

/**
 * @brief Extracts the optional Prompt result description.
 * @param event Successful `prompts/get` event.
 * @return Description, or nullopt.
 */
std::optional<std::string> description(const ClientEvent &event);

/**
 * @brief Extracts text from text Prompt message content blocks.
 * @param event Successful Prompt result event.
 * @return Text values in message order; non-text content is skipped.
 */
std::vector<std::string> textMessages(const ClientEvent &event);
}  // namespace PromptsEventHelper

}  // namespace CppMcpClient
