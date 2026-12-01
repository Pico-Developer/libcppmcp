// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Prompt.h"

namespace McpShellServerExample {

/**
 * @brief A guide prompt instructing the LLM on how to properly use the shell
 * tools.
 *
 * Returned content follows the MCP `prompts/get` shape (e.g. `description` +
 * `messages`).
 */
class ShellUsageGuidePrompt : public CppMcpServer::Prompt {
 public:
  /**
   * @brief Defines the prompt.
   */
  ShellUsageGuidePrompt();

  /**
   * @brief Builds MCP `prompts/get` messages for safe shell Tool usage.
   * @param ctx Per-call execution context.
   * @param arguments Validated Prompt argument strings.
   * @return MCP prompt result object containing description and messages.
   */
  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;
};

/**
 * @brief A guide for using resources/list + resources/read with this server.
 */
class ShellResourcesGuidePrompt : public CppMcpServer::Prompt {
 public:
  /**
   * @brief Defines the prompt.
   */
  ShellResourcesGuidePrompt();

  /**
   * @brief Builds MCP `prompts/get` messages for Resource discovery and
   * reading.
   * @param ctx Per-call execution context.
   * @param arguments Validated Prompt argument strings.
   * @return MCP prompt result object containing description and messages.
   */
  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;
};

/**
 * @brief A reusable prompt template for safely executing user-provided code via
 * the shell tools.
 *
 * Use via MCP `prompts/get` with arguments (recommended):
 * - `code` (required): the code snippet
 * - `language` (optional): e.g. "bash", "python", "node", "sh"
 * - `shellId` (optional): existing shell id; if omitted, create one
 * - `async` (optional): boolean; request MCP task execution for long-running
 * commands
 */
class ShellPromptTemplate : public CppMcpServer::Prompt {
 public:
  /**
   * @brief Defines the prompt and its `code`/`language`/`shellId`/`async`
   * arguments.
   */
  ShellPromptTemplate();

  /**
   * @brief Builds MCP `prompts/get` messages tailored to supplied shell-code
   * arguments.
   * @param ctx Per-call execution context.
   * @param arguments Validated Prompt argument strings.
   * @return MCP prompt result object containing description and messages.
   */
  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;
};

}  // namespace McpShellServerExample
