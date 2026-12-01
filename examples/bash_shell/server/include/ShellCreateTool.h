// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

#include "ShellManager.h"

#include <memory>

namespace McpShellServerExample {

/**
 * @brief Tool to create a new interactive bash shell session.
 */
class ShellCreateTool : public CppMcpServer::Tool {
 public:
  /**
   * @brief Constructs the tool.
   * @param manager Shared ShellManager used to create owner-scoped shells.
   */
  explicit ShellCreateTool(std::shared_ptr<ShellManager> manager);

  /**
   * @brief Creates a new owner-scoped shell via MCP `tools/call`.
   * @param ctx Per-call execution context.
   * @param arguments_jsonObj Validated serialized Tool argument object.
   * @return MCP tool result containing `shellId` and status.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  std::shared_ptr<ShellManager> manager_;
};

}  // namespace McpShellServerExample
