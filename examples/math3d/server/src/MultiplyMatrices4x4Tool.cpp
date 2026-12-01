// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "MultiplyMatrices4x4Tool.h"

#include "Math3D.h"

#include <jsoncons/json.hpp>
#include <string>

namespace Math3DServerExample {

CppMcpServer::Tool::Params MultiplyMatrices4x4Tool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "multiply_matrices_4x4";
  params.title = "Multiply 4x4 Matrices";
  params.description =
      "Multiply two 4x4 transformation matrices inline. Use "
      "matrix_multiply for larger dense matrices.";
  // ToolHelper intentionally does not model nested array item schemas.
  // Keep this advanced JSON Schema as raw JSON (or generate it with the
  // application's JSON library) instead of adding helper-on-helper layers.
  params.inputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "left": {
        "type": "array",
        "minItems": 4,
        "maxItems": 4,
        "items": {
          "type": "array",
          "minItems": 4,
          "maxItems": 4,
          "items": {"type": "number"}
        }
      },
      "right": {
        "type": "array",
        "minItems": 4,
        "maxItems": 4,
        "items": {
          "type": "array",
          "minItems": 4,
          "maxItems": 4,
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
  return params;
}

MultiplyMatrices4x4Tool::MultiplyMatrices4x4Tool()
    : CppMcpServer::Tool(makeParams()) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
MultiplyMatrices4x4Tool::execute(const CppMcp::InputContext &ctx,
                                 const std::string &arguments_jsonObj) {
  (void)ctx;
  // JsonHelper is meant for primitive/object member extraction, not nested
  // matrix traversal. Parse once with the application JSON library here.
  const jsoncons::json arguments = jsoncons::json::parse(arguments_jsonObj);
  Matrix left;
  Matrix right;
  std::string error;
  if (!parseMatrix(arguments.at("left"), "left", 16, left, error) ||
      !parseMatrix(arguments.at("right"), "right", 16, right, error)) {
    return CppMcp::CallToolResult::makeText(error, {}, true);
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
