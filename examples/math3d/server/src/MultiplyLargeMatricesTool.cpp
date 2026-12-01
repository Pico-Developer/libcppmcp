// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "MultiplyLargeMatricesTool.h"

#include "Math3D.h"

#include <jsoncons/json.hpp>
#include <string>

namespace Math3DServerExample {

CppMcpServer::Tool::Params MultiplyLargeMatricesTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "matrix_multiply";
  params.title = "Multiply Large Matrices";
  params.description =
      "Multiply compatible dense matrices larger than 4x4. This operation "
      "requires the MCP tasks extension and returns a taskId to poll.";
  // ToolHelper covers common primitive object properties, but not nested
  // matrix row/item schemas. Raw JSON is clearer for this advanced schema.
  params.inputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "left": {
        "type": "array",
        "minItems": 1,
        "items": {
          "type": "array",
          "minItems": 1,
          "items": {"type": "number"}
        }
      },
      "right": {
        "type": "array",
        "minItems": 1,
        "items": {
          "type": "array",
          "minItems": 1,
          "items": {"type": "number"}
        }
      }
    },
    "required": ["left", "right"],
    "additionalProperties": false
  })";
  params.outputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "rows": {"type": "integer"},
      "columns": {"type": "integer"},
      "product": {
        "type": "array",
        "minItems": 1,
        "items": {
          "type": "array",
          "minItems": 1,
          "items": {"type": "number"}
        }
      }
    },
    "required": ["rows", "columns", "product"]
  })";
  params.annotations.readOnlyHint = true;
  params.annotations.idempotentHint = true;
  params.taskSupport = CppMcp::TaskSupport::Required;
  return params;
}

MultiplyLargeMatricesTool::MultiplyLargeMatricesTool()
    : CppMcpServer::Tool(makeParams()) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
MultiplyLargeMatricesTool::execute(const CppMcp::InputContext &ctx,
                                   const std::string &arguments_jsonObj) {
  (void)ctx;
  // The matrices are large nested arrays, so parse once with the application
  // JSON library rather than calling JsonHelper repeatedly.
  const jsoncons::json arguments = jsoncons::json::parse(arguments_jsonObj);
  Matrix left;
  Matrix right;
  std::string error;
  constexpr std::size_t kMaxMatrixElements = 256 * 256;
  if (!parseMatrix(arguments.at("left"), "left", kMaxMatrixElements, left,
                   error) ||
      !parseMatrix(arguments.at("right"), "right", kMaxMatrixElements, right,
                   error)) {
    return CppMcp::CallToolResult::makeText(error, {}, true);
  }
  if (left.columns() != right.rows()) {
    return CppMcp::CallToolResult::makeText(
        "left columns must equal right rows", {}, true);
  }
  if (left.rows() <= 4 && left.columns() <= 4 && right.rows() <= 4 &&
      right.columns() <= 4) {
    return CppMcp::CallToolResult::makeText(
        "matrix_multiply is for matrices larger than 4x4; use "
        "multiply_matrices_4x4 for 4x4 transforms",
        {}, true);
  }
  if (right.columns() != 0 &&
      left.rows() > kMaxMatrixElements / right.columns()) {
    return CppMcp::CallToolResult::makeText(
        "matrix product exceeds the sample's output size limit", {}, true);
  }

  const Matrix product = multiply(left, right);
  jsoncons::json structured(jsoncons::json_object_arg);
  structured["rows"] = product.rows();
  structured["columns"] = product.columns();
  structured["product"] = product.toJson();
  const std::string structured_jsonval = structured.to_string();
  return CppMcp::CallToolResult::makeText(structured_jsonval,
                                          structured_jsonval);
}

}  // namespace Math3DServerExample
