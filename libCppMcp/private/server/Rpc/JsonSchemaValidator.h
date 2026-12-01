// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include <string>

namespace CppMcpServer {

/**
 * @brief Reusable JSON Schema 2020-12 validation service.
 *
 * Backed by `jsoncons::jsonschema`, which implements the full JSON Schema
 * 2020-12 vocabulary (including `$ref`/`$defs`, `dependentRequired`,
 * `prefixItems`, `unevaluatedProperties`/`unevaluatedItems`, and
 * `$dynamicRef`/`$dynamicAnchor`). Two responsibilities:
 *
 * - `checkSupportedFeatures`: a registration-time guardrail. It rejects a
 *   declared `$schema` dialect other than 2020-12 (an absent `$schema` defaults
 *   to 2020-12) and rejects documents that are not valid 2020-12 schemas. Any
 *   valid 2020-12 keyword is accepted.
 * - `validate`: validate a JSON value against a schema and report the first
 *   error with a JSON-Pointer-rooted summary.
 */
class JsonSchemaValidator {
 public:
  struct Result {
    bool ok = true;
    std::string error;
  };

  /**
   * @brief Reject non-2020-12 dialects and malformed schema documents.
   *
   * Used at tool registration time. Returns ok=false with a descriptive error
   * when the schema declares an unsupported dialect or is not a valid JSON
   * Schema 2020-12 document.
   */
  static Result checkSupportedFeatures(const jsoncons::json &schema);

  /**
   * @brief Validate `value` against `schema` using JSON Schema 2020-12.
   */
  static Result validate(const jsoncons::json &value,
                         const jsoncons::json &schema);
};

}  // namespace CppMcpServer
