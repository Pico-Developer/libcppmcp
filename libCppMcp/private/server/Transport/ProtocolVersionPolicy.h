// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

namespace CppMcpServer {

/**
 * @brief Normalization for the `MCP-Protocol-Version` HTTP header.
 *
 * Some HTTP stacks concatenate repeated headers into a comma-separated list.
 * This policy accepts such a list only if all values are identical after
 * trimming, and returns the single canonical value (empty string if the header
 * is inconsistent).
 */
class ProtocolVersionPolicy {
 public:
  static std::string normalize(const std::string &headerValue);
};

}  // namespace CppMcpServer
