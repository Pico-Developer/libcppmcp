// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Prompt.h"

namespace McpShellServerExample {

/**
 * @brief A prompt designed to help the LLM analyze raw bash output.
 */
class AnalyzeOutputPrompt : public CppMcpServer::Prompt {
 public:
  /**
   * @brief Defines the prompt and its required `output` argument.
   */
  AnalyzeOutputPrompt();

  /**
   * @brief Builds MCP `prompts/get` messages that ask the model to analyze
   * shell output.
   * @param ctx Per-call execution context.
   * @param arguments Validated Prompt argument strings.
   * @return MCP prompt result object containing description and messages.
   */
  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;
};

}  // namespace McpShellServerExample
