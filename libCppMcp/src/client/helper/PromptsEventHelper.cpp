// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/PromptsEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

std::optional<CppMcp::ListPromptsResult> PromptsEventHelper::listResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::PromptsList))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::listPromptsResultFromJson(*result)
                            : std::nullopt;
}

std::vector<std::string> PromptsEventHelper::names(const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ListPromptsResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  values.reserve(parsed->prompts.size());
  for (const CppMcp::PromptDefinition &prompt : parsed->prompts) {
    values.push_back(prompt.name);
  }
  return values;
}

std::optional<CppMcp::PromptDefinition> PromptsEventHelper::find(
    const ClientEvent &event, const std::string &name) {
  const std::optional<CppMcp::ListPromptsResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return std::nullopt;
  }
  for (const CppMcp::PromptDefinition &prompt : parsed->prompts) {
    if (prompt.name == name) {
      return prompt;
    }
  }
  return std::nullopt;
}

std::optional<CppMcp::GetPromptResult> PromptsEventHelper::promptResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::PromptsGet))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::getPromptResultFromJson(*result)
                            : std::nullopt;
}

std::optional<std::string> PromptsEventHelper::description(
    const ClientEvent &event) {
  const std::optional<CppMcp::GetPromptResult> parsed = promptResult(event);
  return parsed.has_value() ? parsed->description : std::nullopt;
}

std::vector<std::string> PromptsEventHelper::textMessages(
    const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::GetPromptResult> parsed = promptResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  for (const CppMcp::PromptMessage &message : parsed->messages) {
    if (std::holds_alternative<CppMcp::TextContent>(message.content.value)) {
      values.push_back(
          std::get<CppMcp::TextContent>(message.content.value).text);
    }
  }
  return values;
}

}  // namespace CppMcpClient
