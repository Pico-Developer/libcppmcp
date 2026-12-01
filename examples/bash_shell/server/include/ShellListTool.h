// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

#include "ShellManager.h"

#include <memory>

namespace McpShellServerExample {

/**
 * @brief Tool to list all currently active shell processes for a client.
 */
class ShellListTool : public CppMcpServer::Tool {
 public:
  /**
   * @brief Constructs the tool.
   * @param manager Shared ShellManager used to enumerate shells.
   */
  explicit ShellListTool(std::shared_ptr<ShellManager> manager);

  /**
   * @brief Lists shells owned by the calling principal via MCP `tools/call`.
   * @param ctx Per-call execution context.
   * @param arguments_jsonObj Validated serialized Tool argument object.
   * @return Result containing an array of shells with `id` and `active`.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  std::shared_ptr<ShellManager> manager_;
};

}  // namespace McpShellServerExample
