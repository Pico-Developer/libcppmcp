// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CppMcp {

/**
 * @brief JSON-library-neutral accessors for serialized JSON objects.
 *
 * Client and server applications can use these optional helpers to extract
 * common field shapes without choosing a JSON library. Every returned value is
 * owned. Missing, malformed, or type-mismatched fields produce an empty result.
 */
namespace JsonHelper {
/**
 * @brief Tests whether an object contains a member with any JSON value.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return True when the object is valid and contains the member.
 */
bool hasMember(const std::string &object_jsonObj, const std::string &name);

/**
 * @brief Extracts any JSON member as an owned serialized value.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Complete serialized member value, or nullopt.
 */
std::optional<std::string> memberJsonVal(const std::string &object_jsonObj,
                                         const std::string &name);

/**
 * @brief Extracts an object-valued member.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Complete serialized member object, or nullopt.
 */
std::optional<std::string> objectMemberJsonObj(
    const std::string &object_jsonObj, const std::string &name);

/**
 * @brief Extracts a string member.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Owned string, or nullopt.
 */
std::optional<std::string> stringMember(const std::string &object_jsonObj,
                                        const std::string &name);

/**
 * @brief Extracts an integer representable by `std::int64_t`.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Signed integer, or nullopt.
 */
std::optional<std::int64_t> signedIntegerMember(
    const std::string &object_jsonObj, const std::string &name);

/**
 * @brief Extracts a nonnegative integer representable by `std::uint64_t`.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Unsigned integer, or nullopt.
 */
std::optional<std::uint64_t> unsignedIntegerMember(
    const std::string &object_jsonObj, const std::string &name);

/**
 * @brief Extracts any finite JSON number as a double.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Number, or nullopt.
 */
std::optional<double> numberMember(const std::string &object_jsonObj,
                                   const std::string &name);

/**
 * @brief Extracts a boolean member.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Boolean value, or nullopt.
 */
std::optional<bool> booleanMember(const std::string &object_jsonObj,
                                  const std::string &name);

/**
 * @brief Extracts a strict array of strings.
 * @param object_jsonObj Serialized object to inspect.
 * @param name Member name.
 * @return Owned strings in array order. A valid empty array returns an engaged
 * empty vector; missing, malformed, or type-mismatched values return nullopt.
 */
std::optional<std::vector<std::string>> stringArrayMember(
    const std::string &object_jsonObj, const std::string &name);
}  // namespace JsonHelper

}  // namespace CppMcp
