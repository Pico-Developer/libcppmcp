// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/helper/CompletionHelper.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace CppMcpServer {

CppMcp::CompletionResult CompletionHelper::prefixMatches(
    const std::vector<std::string> &candidates, const std::string &prefix,
    std::size_t maximum_values) {
  CppMcp::CompletionResult result;
  const std::size_t effective_maximum =
      std::min(maximum_values, CppMcp::kMaxCompletionValues);
  std::size_t total = 0;
  for (const std::string &candidate : candidates) {
    if (candidate.rfind(prefix, 0) != 0) {
      continue;
    }
    ++total;
    if (result.values.size() < effective_maximum) {
      result.values.push_back(candidate);
    }
  }
  const std::uintmax_t total_value = total;
  const std::uintmax_t maximum_total =
      static_cast<std::uintmax_t>(std::numeric_limits<std::int64_t>::max());
  result.total =
      static_cast<std::int64_t>(std::min(total_value, maximum_total));
  result.hasMore = total > result.values.size();
  return result;
}

}  // namespace CppMcpServer
