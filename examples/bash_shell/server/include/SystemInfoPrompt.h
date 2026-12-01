// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Prompt.h"

namespace McpShellServerExample {

/**
 * @brief A prompt providing a predefined script for collecting system
 * information.
 */
class SystemInfoPrompt : public CppMcpServer::Prompt {
 public:
  /**
   * @brief Defines the prompt.
   */
  SystemInfoPrompt();

  /**
   * @brief Builds MCP `prompts/get` messages containing a system-information
   * shell script.
   * @param ctx Per-call execution context.
   * @param arguments Validated Prompt argument strings.
   * @return MCP prompt result object containing description and messages.
   */
  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;
};

}  // namespace McpShellServerExample
