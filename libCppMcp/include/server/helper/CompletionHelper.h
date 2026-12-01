// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MCPTypes.h"

#include <cstddef>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Convenience builders for common Completion results.
 */
namespace CompletionHelper {
/**
 * @brief Selects candidates that begin with a partial value.
 * @param candidates Candidate values in ranking order.
 * @param prefix Current partial argument value.
 * @param maximum_values Requested maximum returned values. Values above the
 * MCP limit are clamped to `CppMcp::kMaxCompletionValues`; zero returns none.
 * @return Completion result preserving candidate order, with `total` set to
 * the full number of matches and `hasMore` set when matches were truncated.
 */
CppMcp::CompletionResult prefixMatches(
    const std::vector<std::string> &candidates, const std::string &prefix,
    std::size_t maximum_values = CppMcp::kMaxCompletionValues);
}  // namespace CompletionHelper

}  // namespace CppMcpServer
