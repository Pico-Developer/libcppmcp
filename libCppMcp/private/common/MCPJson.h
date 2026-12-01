// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <jsoncons/json.hpp>
#include <limits>
#include <optional>
#include <set>
#include <string>

namespace CppMcp {

/**
 * @brief Parses a UTF-8 JSON string without throwing.
 * @param text Serialized JSON text.
 * @return Parsed JSON value, or std::nullopt on parse failure.
 */
std::optional<jsoncons::json> parseJson(const std::string &text);

/**
 * @brief Serializes a JSON value without whitespace for JSON-RPC transport
 * framing.
 * @param value JSON value to serialize.
 * @return Compact JSON string.
 */
std::string dumpCompact(const jsoncons::json &value);

/**
 * @brief Validates the basic ASCII syntax of an absolute URI.
 *
 * The value must contain an RFC 3986-style scheme, use only URI characters,
 * and contain only complete percent-encoded octets. URI templates are
 * intentionally not accepted by this helper.
 * @param value Candidate URI.
 * @return True when `value` is a syntactically valid absolute URI.
 */
bool isValidUri(const std::string &value);

/**
 * @brief Validates an RFC 6570 URI-template string.
 *
 * Relative and absolute templates are accepted. Expressions must use valid
 * operators, variable names, and modifiers; literal text must use
 * URI-template literal characters, valid UTF-8 `ucschar` code points, or
 * complete percent-encoded octets.
 * @param value Candidate URI template.
 * @return True when `value` is syntactically valid.
 */
bool isValidUriTemplate(const std::string &value);

/**
 * @brief Validates an MCP `_meta` key.
 * @param key Candidate key.
 * @return True when the key follows the optional-prefix/name grammar.
 */
bool isValidMetaKey(const std::string &key);

/**
 * @brief Finds an object member without throwing on non-objects.
 *
 * Returns a pointer to the member value, or nullptr when `object` is not an
 * object or the key is absent. Lets callers read a member with a single lookup
 * instead of a separate `contains` + `at` pair.
 * @param object Candidate JSON object.
 * @param key Member name.
 * @return Pointer to the member value, or nullptr when absent.
 */
const jsoncons::json *findMember(const jsoncons::json &object, const char *key);

/**
 * @brief Reads an object string member with a fallback.
 * @param object Candidate JSON object.
 * @param key Member name.
 * @param fallback Value returned when the member is absent or not a string.
 * @return String member or fallback.
 */
std::string getStringOr(const jsoncons::json &object, const char *key,
                        const std::string &fallback = {});

/**
 * @brief Converts a JSON integer value to a clamped `int`.
 * @param value JSON value to convert.
 * @param fallback Returned for non-integer values or invalid bounds.
 * @param min_value Minimum allowed output.
 * @param max_value Maximum allowed output.
 * @return Converted and clamped integer.
 */
int jsonValueToIntOr(const jsoncons::json &value, int fallback = 0,
                     int min_value = std::numeric_limits<int>::min(),
                     int max_value = std::numeric_limits<int>::max());

/**
 * @brief Reads any object member with a fallback.
 * @param object Candidate JSON object.
 * @param key Member name.
 * @param fallback Value returned when the member is absent.
 * @return Member value or fallback.
 */
jsoncons::json getMemberOr(
    const jsoncons::json &object, const char *key,
    const jsoncons::json &fallback = jsoncons::json::null());

/**
 * @brief Reads an object member expected to be an object.
 * @param object Candidate JSON object.
 * @param key Member name.
 * @param fallback Value returned when the member is absent or not an object.
 * @return Member value or fallback.
 */
jsoncons::json getObjectMemberOr(
    const jsoncons::json &object, const char *key,
    const jsoncons::json &fallback = jsoncons::json::object());

/**
 * @brief Validates the JSON-RPC RequestId type accepted by MCP.
 * @param id Candidate request identifier.
 * @return True for string or integer identifiers.
 */
bool isJsonRpcId(const jsoncons::json &id);

/**
 * @brief Validates the MCP progress token type.
 * @param token Candidate `_meta.progressToken`.
 * @return True for string or integer tokens.
 */
bool isProgressToken(const jsoncons::json &token);

/**
 * @brief Validates a JSON-RPC response object used for client-to-server
 * response messages.
 * @param value Candidate response object.
 * @return True when the response has `jsonrpc`, `id`, and exactly one of
 * result/error.
 */
bool isValidJsonRpcResponse(const jsoncons::json &value);

/**
 * @brief Validates a JSON-RPC notification object.
 * @param value Candidate notification.
 * @return True when the value has JSON-RPC 2.0, a string method, no id or
 * response fields, and optional object params.
 */
bool isValidJsonRpcNotification(const jsoncons::json &value);

/**
 * @brief Converts a JSON-RPC request id into display text.
 * @param id JSON-RPC string or integer id.
 * @return Human-readable id, or empty string for invalid ids.
 */
std::string jsonRpcIdToString(const jsoncons::json &id);

/**
 * @brief Converts a JSON-RPC request id into a type-preserving map key.
 * @param id JSON-RPC string or integer id.
 * @return Internal key preserving string/integer/unsigned distinctions.
 */
std::string jsonRpcIdToKey(const jsoncons::json &id);

}  // namespace CppMcp
