// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

namespace Math3DServerExample {

/**
 * @brief Implements the inline MCP `multiply_numbers` Tool.
 *
 * The Tool accepts finite numeric `left` and `right` arguments and returns
 * their product as structured content under `result`. It is marked read-only
 * and idempotent.
 */
class MultiplyNumbersTool final : public CppMcpServer::Tool {
 public:
  /** @brief Constructs the immutable `multiply_numbers` Tool definition. */
  MultiplyNumbersTool();

  /**
   * @brief Multiplies the two validated scalar arguments.
   * @param ctx Per-call execution context; unused by this inline Tool.
   * @param arguments_jsonObj Serialized object containing numeric `left` and
   * `right`.
   * @return Structured product, or an in-band Tool error for invalid/non-finite
   * input or output.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
};

}  // namespace Math3DServerExample
