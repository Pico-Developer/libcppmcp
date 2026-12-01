// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

namespace Math3DServerExample {

/**
 * @brief Implements the inline MCP `add_numbers` Tool.
 *
 * The Tool accepts finite numeric `left` and `right` arguments and returns
 * their sum as structured content under `result`. It is marked read-only and
 * idempotent, making it a small connection and Tool-call smoke test.
 */
class AddNumbersTool final : public CppMcpServer::Tool {
 public:
  /** @brief Constructs the immutable `add_numbers` Tool definition. */
  AddNumbersTool();

  /**
   * @brief Adds the two validated scalar arguments.
   * @param ctx Per-call execution context; unused by this inline Tool.
   * @param arguments_jsonObj Serialized object containing numeric `left` and
   * `right`.
   * @return Structured sum, or an in-band Tool error for invalid/non-finite
   * input or output.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
};

}  // namespace Math3DServerExample
