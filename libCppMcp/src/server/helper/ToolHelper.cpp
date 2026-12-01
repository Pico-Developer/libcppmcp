// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/helper/ToolHelper.h"

#include "private/common/MCPJson.h"

#include <cmath>
#include <set>
#include <stdexcept>

namespace CppMcpServer {
namespace {

const char *propertyTypeName(ToolHelper::PropertyType type) {
  switch (type) {
    case ToolHelper::PropertyType::String:
      return "string";
    case ToolHelper::PropertyType::Integer:
      return "integer";
    case ToolHelper::PropertyType::Number:
      return "number";
    case ToolHelper::PropertyType::Boolean:
      return "boolean";
    case ToolHelper::PropertyType::Object:
      return "object";
    case ToolHelper::PropertyType::Array:
      return "array";
  }
  throw std::invalid_argument("unsupported Tool property type");
}

bool isNumericType(ToolHelper::PropertyType type) {
  return type == ToolHelper::PropertyType::Integer ||
         type == ToolHelper::PropertyType::Number;
}

void validateProperty(const ToolHelper::Property &property) {
  if (property.name.empty()) {
    throw std::invalid_argument("Tool schema property name must not be empty");
  }
  if (!property.enumValues.empty() &&
      property.type != ToolHelper::PropertyType::String) {
    throw std::invalid_argument(
        "Tool schema enum values require a string property");
  }
  if ((property.minimum.has_value() || property.maximum.has_value()) &&
      !isNumericType(property.type)) {
    throw std::invalid_argument(
        "Tool schema numeric bounds require an integer or number property");
  }
  if ((property.minLength.has_value() || property.maxLength.has_value()) &&
      property.type != ToolHelper::PropertyType::String) {
    throw std::invalid_argument(
        "Tool schema length bounds require a string property");
  }
  if (property.minimum.has_value() && !std::isfinite(*property.minimum)) {
    throw std::invalid_argument("Tool schema minimum must be finite");
  }
  if (property.maximum.has_value() && !std::isfinite(*property.maximum)) {
    throw std::invalid_argument("Tool schema maximum must be finite");
  }
  if (property.minimum.has_value() && property.maximum.has_value() &&
      *property.minimum > *property.maximum) {
    throw std::invalid_argument("Tool schema minimum must not exceed maximum");
  }
  if (property.minLength.has_value() && property.maxLength.has_value() &&
      *property.minLength > *property.maxLength) {
    throw std::invalid_argument(
        "Tool schema minLength must not exceed maxLength");
  }
  std::set<std::string> enum_values;
  for (const std::string &value : property.enumValues) {
    if (!enum_values.insert(value).second) {
      throw std::invalid_argument("Tool schema enum values must be unique");
    }
  }
}

jsoncons::json propertySchema(const ToolHelper::Property &property) {
  validateProperty(property);
  jsoncons::json schema(jsoncons::json_object_arg);
  schema["type"] = propertyTypeName(property.type);
  if (property.description.has_value()) {
    schema["description"] = *property.description;
  }
  if (!property.enumValues.empty()) {
    schema["enum"] = jsoncons::json::array();
    for (const std::string &value : property.enumValues) {
      schema["enum"].push_back(value);
    }
  }
  if (property.minimum.has_value()) {
    schema["minimum"] = *property.minimum;
  }
  if (property.maximum.has_value()) {
    schema["maximum"] = *property.maximum;
  }
  if (property.minLength.has_value()) {
    schema["minLength"] = *property.minLength;
  }
  if (property.maxLength.has_value()) {
    schema["maxLength"] = *property.maxLength;
  }
  return schema;
}

}  // namespace

std::string ToolHelper::emptyObjectSchemaJsonObj() {
  return objectSchemaJsonObj({}, false);
}

std::string ToolHelper::objectSchemaJsonObj(
    const std::vector<Property> &properties, bool allow_additional_properties) {
  jsoncons::json schema(jsoncons::json_object_arg);
  schema["type"] = "object";
  schema["properties"] = jsoncons::json::object();
  schema["additionalProperties"] = allow_additional_properties;

  std::set<std::string> names;
  for (const Property &property : properties) {
    if (!names.insert(property.name).second) {
      throw std::invalid_argument("Tool schema property names must be unique");
    }
    schema["properties"][property.name] = propertySchema(property);
    if (property.required) {
      if (!schema.contains("required")) {
        schema["required"] = jsoncons::json::array();
      }
      schema["required"].push_back(property.name);
    }
  }

  return CppMcp::dumpCompact(schema);
}

}  // namespace CppMcpServer
