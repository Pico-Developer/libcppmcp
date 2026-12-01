// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

#include "ShellManager.h"

#include <functional>
#include <memory>

namespace McpShellServerExample {

/**
 * @brief Tool to execute a command within a specific bash shell session.
 *
 * After executing a command, the tool emits
 * `notifications/resources/list_changed` because the command may have changed
 * the shell's working directory or modified files -- server/resources.md.
 */
class ShellExecuteTool : public CppMcpServer::Tool {
 public:
  using ResourcesChangedCallback = std::function<void()>;

  /**
   * @brief Constructs the tool.
   * @param manager Shared ShellManager used to look up active shells.
   * @param resources_changed Broadcast callback supplied by the owning server.
   */
  ShellExecuteTool(std::shared_ptr<ShellManager> manager,
                   ResourcesChangedCallback resources_changed);

  /**
   * @brief Executes a command synchronously in a shell.
   *
   * Returns the full output in the tool response. Because task support is
   * optional, the server may execute it as a task whenever the current request
   * declares the tasks extension; no task opt-in parameter exists.
   * @param ctx Per-call execution context.
   * @param arguments_jsonObj Validated serialized Tool argument object.
   * @return MCP tool result with text content containing command output or an
   * execution error.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  std::shared_ptr<ShellManager> manager_;
  ResourcesChangedCallback resources_changed_;
};

}  // namespace McpShellServerExample
