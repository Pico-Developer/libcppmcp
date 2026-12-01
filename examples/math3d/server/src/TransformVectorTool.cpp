// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "TransformVectorTool.h"

#include "Math3D.h"

#include <jsoncons/json.hpp>
#include <string>
#include <vector>

namespace Math3DServerExample {

CppMcpServer::Tool::Params TransformVectorTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "transform_vector";
  params.title = "Transform Vector";
  params.description =
      "Apply a 4x4 transformation matrix to a homogeneous [x, y, z, w] "
      "vector.";
  // ToolHelper intentionally stops at primitive/common object properties.
  // Nested array constraints such as this matrix/vector schema should remain
  // raw JSON or be generated with the application's JSON library.
  params.inputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "matrix": {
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
      "vector": {
        "type": "array",
        "minItems": 4,
        "maxItems": 4,
        "items": {"type": "number"}
      }
    },
    "required": ["matrix", "vector"],
    "additionalProperties": false
  })";
  params.outputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "vector": {
        "type": "array",
        "minItems": 4,
        "maxItems": 4,
        "items": {"type": "number"}
      }
    },
    "required": ["vector"]
  })";
  params.annotations.readOnlyHint = true;
  params.annotations.idempotentHint = true;
  return params;
}

TransformVectorTool::TransformVectorTool() : CppMcpServer::Tool(makeParams()) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
TransformVectorTool::execute(const CppMcp::InputContext &ctx,
                             const std::string &arguments_jsonObj) {
  (void)ctx;
  // JsonHelper can return an array member as raw JSON via memberJsonVal(), but
  // matrix arithmetic still needs full nested traversal. Parsing once is the
  // simpler choice for this Tool.
  const jsoncons::json arguments = jsoncons::json::parse(arguments_jsonObj);

  Matrix matrix;
  std::vector<double> vector;
  std::string error;
  if (!parseMatrix(arguments.at("matrix"), "matrix", 16, matrix, error) ||
      matrix.rows() != 4 || matrix.columns() != 4) {
    return CppMcp::CallToolResult::makeText(
        error.empty() ? "matrix must be 4x4" : error, {}, true);
  }
  if (!parseVector(arguments.at("vector"), "vector", 4, vector, error)) {
    return CppMcp::CallToolResult::makeText(error, {}, true);
  }

  jsoncons::json structured(jsoncons::json_object_arg);
  structured["vector"] = transformVector(matrix, vector);
  const std::string structured_jsonval = structured.to_string();
  return CppMcp::CallToolResult::makeText(structured_jsonval,
                                          structured_jsonval);
}

}  // namespace Math3DServerExample
