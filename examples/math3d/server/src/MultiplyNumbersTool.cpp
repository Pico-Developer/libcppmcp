// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "MultiplyNumbersTool.h"

#include <cmath>
#include <jsoncons/json.hpp>
#include <string>

namespace Math3DServerExample {

CppMcpServer::Tool::Params MultiplyNumbersTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "multiply_numbers";
  params.title = "Multiply Numbers";
  params.description =
      "Multiply two scalar numbers. This simple inline Tool is useful for a "
      "quick MCP connection test.";
  // ToolHelper can generate this common object schema after including
  // "server/helper/ToolHelper.h":
  // CppMcpServer::ToolHelper::Property left;
  // left.name = "left";
  // left.type = CppMcpServer::ToolHelper::PropertyType::Number;
  // left.required = true;
  // CppMcpServer::ToolHelper::Property right = left;
  // right.name = "right";
  // params.inputSchema_jsonObj =
  //     CppMcpServer::ToolHelper::objectSchemaJsonObj({left, right});
  params.inputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "left": {"type": "number"},
      "right": {"type": "number"}
    },
    "required": ["left", "right"],
    "additionalProperties": false
  })";
  // ToolHelper::objectSchemaJsonObj(...) can also build this one-property
  // output schema. The literal keeps the complete advertised shape nearby.
  params.outputSchema_jsonObj = R"({
    "type": "object",
    "properties": {
      "result": {"type": "number"}
    },
    "required": ["result"],
    "additionalProperties": false
  })";
  params.annotations.readOnlyHint = true;
  params.annotations.idempotentHint = true;
  return params;
}

MultiplyNumbersTool::MultiplyNumbersTool() : CppMcpServer::Tool(makeParams()) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
MultiplyNumbersTool::execute(const CppMcp::InputContext &ctx,
                             const std::string &arguments_jsonObj) {
  (void)ctx;
  // After including "common/helper/JsonHelper.h", JsonHelper can read the two
  // numbers without exposing a JSON DOM:
  // const auto left =
  //     CppMcp::JsonHelper::numberMember(arguments_jsonObj, "left");
  // const auto right =
  //     CppMcp::JsonHelper::numberMember(arguments_jsonObj, "right");
  const jsoncons::json arguments = jsoncons::json::parse(arguments_jsonObj);
  const double result =
      arguments.at("left").as<double>() * arguments.at("right").as<double>();
  if (!std::isfinite(result)) {
    return CppMcp::CallToolResult::makeText("result is not finite", {}, true);
  }

  jsoncons::json structured(jsoncons::json_object_arg);
  structured["result"] = result;
  const std::string structured_jsonval = structured.to_string();
  return CppMcp::CallToolResult::makeText(structured_jsonval,
                                          structured_jsonval);
}

}  // namespace Math3DServerExample
