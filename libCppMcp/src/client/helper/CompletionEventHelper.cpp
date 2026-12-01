// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/CompletionEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

std::optional<CppMcp::CompletionResult> CompletionEventHelper::result(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::CompletionComplete))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed =
      EventExtraction::responseResult(event);
  return parsed.has_value() ? CppMcp::completionResultFromJson(*parsed)
                            : std::nullopt;
}

std::vector<std::string> CompletionEventHelper::values(
    const ClientEvent &event) {
  const std::optional<CppMcp::CompletionResult> parsed = result(event);
  return parsed.has_value() ? parsed->values : std::vector<std::string>();
}

std::optional<std::int64_t> CompletionEventHelper::total(
    const ClientEvent &event) {
  const std::optional<CppMcp::CompletionResult> parsed = result(event);
  return parsed.has_value() ? parsed->total : std::nullopt;
}

bool CompletionEventHelper::hasMore(const ClientEvent &event) {
  const std::optional<CppMcp::CompletionResult> parsed = result(event);
  return parsed.has_value() && parsed->hasMore.value_or(false);
}

}  // namespace CppMcpClient
