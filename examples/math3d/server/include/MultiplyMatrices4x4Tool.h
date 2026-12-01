// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

namespace Math3DServerExample {

/**
 * @brief Implements inline multiplication of two 4x4 transformation matrices.
 *
 * `multiply_matrices_4x4` is the low-latency matrix path. Both matrices must
 * be exactly 4x4, finite, rectangular, and dimensionally compatible. Larger
 * dense products belong to `MultiplyLargeMatricesTool`.
 */
class MultiplyMatrices4x4Tool final : public CppMcpServer::Tool {
 public:
  /** @brief Constructs the immutable `multiply_matrices_4x4` Tool. */
  MultiplyMatrices4x4Tool();

  /**
   * @brief Multiplies the `left` and `right` 4x4 matrices inline.
   * @param ctx Per-call execution context; unused by this inline Tool.
   * @param arguments_jsonObj Serialized object containing two nested numeric
   * arrays.
   * @return Structured rows, columns, and product matrix, or an in-band Tool
   * error when validation fails.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
};

}  // namespace Math3DServerExample
