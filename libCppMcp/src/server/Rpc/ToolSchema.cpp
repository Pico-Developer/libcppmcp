// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Rpc/ToolSchema.h"

#include "private/common/MCPTypesJson.h"
#include "private/server/Rpc/JsonSchemaValidator.h"

#include <stdexcept>
#include <string>

namespace CppMcpServer {
namespace {

bool hasObjectType(const jsoncons::json &schema) {
  const jsoncons::json *type = CppMcp::findMember(schema, "type");
  return type != nullptr && type->is_string() &&
         type->as<std::string>() == "object";
}

jsoncons::json effectiveInputSchema(const jsoncons::json &schema) {
  if (!schema.empty()) {
    return schema;
  }
  jsoncons::json normalized(jsoncons::json_object_arg);
  normalized["type"] = "object";
  normalized["additionalProperties"] = false;
  return normalized;
}

}  // namespace

jsoncons::json parseToolInputSchema(const std::string &schema_jsonObj) {
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonObjToJson(schema_jsonObj);
  if (!parsed.has_value()) {
    throw std::invalid_argument(
        "Tool::Params.inputSchema must contain one JSON object");
  }
  if (!parsed->empty() && !hasObjectType(*parsed)) {
    throw std::invalid_argument(
        "Tool::Params.inputSchema must declare root type \"object\"");
  }
  const JsonSchemaValidator::Result validation =
      JsonSchemaValidator::checkSupportedFeatures(
          effectiveInputSchema(*parsed));
  if (!validation.ok) {
    throw std::invalid_argument("Tool::Params.inputSchema " + validation.error);
  }
  return *parsed;
}

jsoncons::json parseToolOutputSchema(
    const std::optional<std::string> &schema_jsonObj) {
  if (!schema_jsonObj.has_value()) {
    return nullptr;
  }
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonObjToJson(*schema_jsonObj);
  if (!parsed.has_value()) {
    throw std::invalid_argument(
        "Tool::Params.outputSchema must contain one JSON object");
  }
  const JsonSchemaValidator::Result validation =
      JsonSchemaValidator::checkSupportedFeatures(*parsed);
  if (!validation.ok) {
    throw std::invalid_argument("Tool::Params.outputSchema " +
                                validation.error);
  }
  return *parsed;
}

}  // namespace CppMcpServer
