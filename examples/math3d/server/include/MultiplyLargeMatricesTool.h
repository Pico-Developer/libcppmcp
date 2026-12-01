// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

namespace Math3DServerExample {

/**
 * @brief Implements Task-required multiplication of larger dense matrices.
 *
 * `matrix_multiply` accepts compatible finite matrices when at least one
 * dimension is larger than four. The Tool declares
 * `CppMcp::TaskSupport::Required`, so clients must advertise the MCP Tasks
 * extension and poll the returned Task to completion.
 */
class MultiplyLargeMatricesTool final : public CppMcpServer::Tool {
 public:
  /** @brief Constructs the immutable Task-required `matrix_multiply` Tool. */
  MultiplyLargeMatricesTool();

  /**
   * @brief Multiplies the `left` and `right` dense matrices.
   * @param ctx Per-call execution context supplied to the Task worker.
   * @param arguments_jsonObj Serialized object containing two nested numeric
   * arrays.
   * @return Structured rows, columns, and product matrix, or an in-band Tool
   * error when dimensions or sample size limits are invalid.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
};

}  // namespace Math3DServerExample
