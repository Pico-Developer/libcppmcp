// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Convenience builders for common Tool JSON Schema shapes.
 *
 * The builder covers the frequent object-input case with primitive properties,
 * required fields, descriptions, numeric bounds, string lengths, and enum
 * values. Applications can still provide any valid JSON Schema 2020-12 object
 * directly through `Tool::Params::inputSchema_jsonObj` for advanced keywords.
 */
namespace ToolHelper {
/** @brief Supported primitive property types for common Tool schemas. */
enum class PropertyType : std::uint8_t {
  /** JSON string. */
  String,
  /** JSON integer. */
  Integer,
  /** JSON number. */
  Number,
  /** JSON boolean. */
  Boolean,
  /** JSON object without nested property declarations. */
  Object,
  /** JSON array without an item schema. */
  Array,
};

/**
 * @brief One property in a common object input schema.
 */
struct Property {
  /** Required property name. */
  std::string name;
  /** JSON type emitted for the property. */
  PropertyType type = PropertyType::String;
  /** Optional user/model-facing description. */
  std::optional<std::string> description;
  /** Whether the property appears in the schema's `required` array. */
  bool required = false;
  /** Optional string enum values. */
  std::vector<std::string> enumValues;
  /** Optional numeric minimum for integer/number properties. */
  std::optional<double> minimum;
  /** Optional numeric maximum for integer/number properties. */
  std::optional<double> maximum;
  /** Optional minimum string length. */
  std::optional<std::uint64_t> minLength;
  /** Optional maximum string length. */
  std::optional<std::uint64_t> maxLength;
};

/**
 * @brief Builds a closed, no-argument object schema.
 * @return `{"type":"object","properties":{},"additionalProperties":false}`.
 */
std::string emptyObjectSchemaJsonObj();

/**
 * @brief Builds an object schema from common property declarations.
 * @param properties Property definitions to include.
 * @param allow_additional_properties Whether undeclared properties are
 * accepted.
 * @return Complete serialized JSON Schema object.
 * @throws std::invalid_argument for empty/duplicate names, invalid constraints,
 * or constraints incompatible with the declared type.
 */
std::string objectSchemaJsonObj(const std::vector<Property> &properties,
                                bool allow_additional_properties = false);
}  // namespace ToolHelper

}  // namespace CppMcpServer
