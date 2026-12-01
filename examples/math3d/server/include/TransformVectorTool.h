// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

namespace Math3DServerExample {

/**
 * @brief Implements the inline MCP `transform_vector` Tool.
 *
 * The Tool applies a 4x4 transformation matrix to one homogeneous vector in
 * `[x, y, z, w]` form. Matrix and vector values must be finite.
 */
class TransformVectorTool final : public CppMcpServer::Tool {
 public:
  /** @brief Constructs the immutable `transform_vector` Tool definition. */
  TransformVectorTool();

  /**
   * @brief Computes `matrix * vector`.
   * @param ctx Per-call execution context; unused by this inline Tool.
   * @param arguments_jsonObj Serialized object containing `matrix` and
   * `vector`.
   * @return Structured four-element transformed vector, or an in-band Tool
   * error when validation fails.
   */
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
};

}  // namespace Math3DServerExample
