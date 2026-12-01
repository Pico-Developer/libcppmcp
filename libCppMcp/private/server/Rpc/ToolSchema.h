// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPTypes.h"

#include <optional>

namespace CppMcpServer {

/**
 * @brief Parses and validates one public Tool input schema.
 * @param schema_jsonObj Neutral serialized schema object.
 * @return Parsed JSON Schema object.
 * @throws std::invalid_argument when the schema is malformed, has a non-object
 * root type, or is not valid JSON Schema 2020-12.
 */
jsoncons::json parseToolInputSchema(const std::string &schema_jsonObj);

/**
 * @brief Parses and validates one optional public Tool output schema.
 * @param schema_jsonObj Neutral serialized schema object, or nullopt.
 * @return Parsed JSON Schema object, or JSON null when absent.
 * @throws std::invalid_argument when the schema is malformed or is not valid
 * JSON Schema 2020-12.
 */
jsoncons::json parseToolOutputSchema(
    const std::optional<std::string> &schema_jsonObj);

}  // namespace CppMcpServer
