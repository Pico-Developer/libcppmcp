// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <string>

namespace CppMcpServer {

class RpcBase;

/**
 * @brief Validates an MCP icon object used by Tools, Resources, and Prompts.
 * @param icon Candidate icon descriptor.
 * @return True when required and optional icon fields have valid types.
 */
bool isValidMcpIcon(const jsoncons::json &icon);

/**
 * @brief Validates an object whose values must all be strings.
 * @param value Candidate string map.
 * @return True when `value` is an object and every member value is a string.
 */
bool isStringMap(const jsoncons::json &value);

/**
 * @brief Serializes typed MCP `Annotations` to their wire JSON object.
 *
 * Shared by Resources and ResourceTemplates, which expose the same
 * audience/priority/lastModified annotation shape. Invalid optional values are
 * omitted to preserve the existing immutable-metadata sanitization contract.
 * @param annotations Typed annotation values.
 * @return MCP annotations object (empty object when nothing valid is set).
 */
jsoncons::json annotationsToJson(const CppMcp::Annotations &annotations);

/**
 * @brief Serializes typed Tool annotations to wire JSON.
 * @param annotations Typed Tool behavior annotations.
 * @return MCP annotations object.
 */
jsoncons::json toolAnnotationsToJson(
    const CppMcp::ToolAnnotations &annotations);

/**
 * @brief Validates an MCP Implementation object.
 * @param implementation Candidate client or server implementation metadata.
 * @return True when required and optional fields match the canonical schema.
 */
bool isValidMcpImplementation(const jsoncons::json &implementation);

/**
 * @brief Validates a per-request MCP RequestMetaObject.
 *
 * This validates required and optional field types, capability shape, and
 * normative `_meta` key grammar. It does not decide whether a syntactically
 * valid protocol version is supported.
 * @param meta Candidate `params._meta` object after transport auth stamping.
 * @return True when the object matches MCP request metadata requirements.
 */
bool isValidRequestMetaObject(const jsoncons::json &meta);

/**
 * @brief Validates generic MCP annotations and optionally ToolAnnotations-like
 * fields.
 * @param annotations Candidate annotations object.
 * @param tool_annotations True to also allow tool-specific hint fields.
 * @return True when all present fields match MCP annotation constraints.
 */
bool isValidMcpAnnotations(const jsoncons::json &annotations,
                           bool tool_annotations = false);

/**
 * @brief Validates MCP ToolAnnotations exactly as defined for Tools.
 * @param annotations Candidate tool annotations object.
 * @return True when only supported tool annotation fields are present with
 * valid types.
 */
bool isValidToolAnnotations(const jsoncons::json &annotations);

/**
 * @brief Validates an MCP tool name against the recommended naming rules.
 *
 * Tool names SHOULD be 1-128 characters and use only uppercase/lowercase ASCII
 * letters, digits, underscore, hyphen, and dot -- server/tools.md (Tool Names).
 * @param name Candidate tool name.
 * @return True when the name is non-empty, at most 128 characters, and only
 * contains `[A-Za-z0-9_.-]`.
 */
bool isValidToolName(const std::string &name);

/**
 * @brief Reports whether a `_meta` key uses an MCP-reserved prefix.
 *
 * A prefix is reserved when its second dot-label is exactly
 * `modelcontextprotocol` or `mcp` (e.g. `io.modelcontextprotocol/`, `dev.mcp/`,
 * `com.mcp.tools/`). `com.example.mcp/` is NOT reserved -- basic.md (General
 * fields: `_meta`).
 * @param key Candidate `_meta` key name.
 * @return True when the key carries a reserved MCP prefix.
 */
bool isReservedMetaPrefix(const std::string &key);

/**
 * @brief Emits the optional MCP metadata common to every listable object
 * (Tools, Resources, ResourceTemplates, Prompts): `title`, sanitized `icons`,
 * and sanitized `_meta`.
 *
 * Annotations are intentionally excluded because their validity rules differ by
 * surface (tool vs. generic annotations) and prompts omit them entirely; each
 * list handler appends annotations itself. Accepts any object exposing
 * `getTitle()`, `getIcons()`, and `getMetaJsonObj()`.
 * @param out Target JSON object receiving the metadata fields.
 * @param object Source MCP object providing the metadata accessors.
 */
void appendCommonMetadata(jsoncons::json &out, const RpcBase &object);

}  // namespace CppMcpServer
