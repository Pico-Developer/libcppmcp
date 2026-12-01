// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MRTR.h"

#include <optional>
#include <string>

namespace CppMcpServer {

/**
 * @brief Typed accessors for MRTR responses stored in `InputContext`.
 *
 * These helpers combine `InputContext::findInputResponseJsonObj()` with the
 * strict public MRTR parsers. Missing or malformed responses return nullopt.
 */
namespace InputContextHelper {
/**
 * @brief Returns one raw input response object.
 * @param context Current Tool, Prompt, or Resource input context.
 * @param key Server-assigned input request key.
 * @return Owned serialized response object, or nullopt.
 */
std::optional<std::string> responseJsonObj(const CppMcp::InputContext &context,
                                           const std::string &key);

/**
 * @brief Parses a sampling response by input key.
 * @param context Current input context.
 * @param key Sampling input request key.
 * @return Owned sampling result, or nullopt.
 */
std::optional<CppMcp::CreateMessageResult> samplingResponse(
    const CppMcp::InputContext &context, const std::string &key);

/**
 * @brief Parses an elicitation response by input key.
 * @param context Current input context.
 * @param key Elicitation input request key.
 * @param request Original elicitation request used for mode/schema validation.
 * @return Owned elicitation result, or nullopt.
 */
std::optional<CppMcp::ElicitResult> elicitationResponse(
    const CppMcp::InputContext &context, const std::string &key,
    const CppMcp::ElicitRequest &request);

/**
 * @brief Parses a roots response by input key.
 * @param context Current input context.
 * @param key Roots input request key.
 * @return Owned roots result, or nullopt.
 */
std::optional<CppMcp::ListRootsResult> rootsResponse(
    const CppMcp::InputContext &context, const std::string &key);
}  // namespace InputContextHelper

}  // namespace CppMcpServer
