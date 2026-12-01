// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <optional>
#include <string>

namespace CppMcpServer {

/**
 * @brief Convenience builders for common typed Prompt results.
 */
namespace PromptHelper {
/**
 * @brief Builds a Prompt result containing one text message.
 * @param role Message author.
 * @param text UTF-8 message text.
 * @param description Optional Prompt result description.
 * @return Completed typed Prompt result.
 */
CppMcp::GetPromptResult textResult(
    CppMcp::MessageRole role, std::string text,
    std::optional<std::string> description = std::nullopt);
}  // namespace PromptHelper

}  // namespace CppMcpServer
