// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include <optional>
#include <string>
#include <vector>

namespace CppMcp {

/**
 * @brief Static path from a JSON object root to an `x-mcp-header` annotated
 * primitive property.
 */
struct McpHeaderParamSpec {
  std::string header_name;
  std::vector<std::string> path;
};

/** @brief Case-insensitive ASCII lowercase helper for HTTP field names. */
std::string asciiLower(std::string s);

/** @brief Case-insensitive ASCII equality helper for HTTP field names. */
bool asciiIEquals(const std::string &a, const std::string &b);

/** @brief Case-insensitive ASCII prefix test for HTTP field names. */
bool asciiStartsWithI(const std::string &value, const std::string &prefix);

/** @brief Returns true when the string is a valid RFC 9110 field-name token. */
bool isValidHttpFieldNameToken(const std::string &s);

/**
 * @brief Encodes a SEP-2243 routing/header value when plain header transport is
 * unsafe or ambiguous.
 */
std::string encodeMcpRoutingHeaderValue(const std::string &value);

/**
 * @brief Decodes a SEP-2243 routing/header value, returning std::nullopt for
 * malformed sentinel/base64 values or invalid raw header bytes.
 */
std::optional<std::string> decodeMcpRoutingHeaderValue(const std::string &raw);

/** @brief Extracts the per-request MCP protocol version from params._meta. */
std::string mcpMessageProtocolVersion(const jsoncons::json &message,
                                      const std::string &fallback = {});

/**
 * @brief Reports whether an HTTP MCP method requires the `Mcp-Name` header.
 * @param method JSON-RPC method name.
 * @return True for Tool, Prompt, Resource, and Task-addressed methods.
 */
bool mcpMethodRequiresRoutingName(const std::string &method);

/** @brief Extracts the SEP-2243 Mcp-Name target for object methods. */
std::string mcpMessageRoutingName(const jsoncons::json &message);

/** @brief Extracts tools/call arguments, or an empty object. */
jsoncons::json mcpMessageArguments(const jsoncons::json &message);

/**
 * @brief Collects statically reachable primitive `x-mcp-header` annotations
 * from a Tool input schema.
 */
std::vector<McpHeaderParamSpec> collectMcpHeaderParamSpecs(
    const jsoncons::json &schema);

/** @brief Returns the JSON value at a static object-property path, if present.
 */
const jsoncons::json *findJsonAtPath(const jsoncons::json &root,
                                     const std::vector<std::string> &path);

/**
 * @brief Converts a JSON primitive allowed by `x-mcp-header` to the canonical
 * header string representation. Null/missing/non-primitive values return empty.
 */
std::optional<std::string> jsonPrimitiveToMcpHeaderString(
    const jsoncons::json &value);

/**
 * @brief Compares a decoded header string to a JSON primitive body value using
 * SEP-2243 comparison rules.
 */
bool mcpHeaderValueMatchesJsonPrimitive(const jsoncons::json &body_value,
                                        const std::string &decoded_header);

}  // namespace CppMcp
