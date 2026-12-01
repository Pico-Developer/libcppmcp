// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/ToolsEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

bool ToolsEventHelper::isListResult(const ClientEvent &event) {
  return listResult(event).has_value();
}

bool ToolsEventHelper::isCallResult(const ClientEvent &event) {
  return callResult(event).has_value();
}

std::optional<CppMcp::ListToolsResult> ToolsEventHelper::listResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::ToolsList))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::listToolsResultFromJson(*result)
                            : std::nullopt;
}

std::vector<std::string> ToolsEventHelper::names(const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ListToolsResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  values.reserve(parsed->tools.size());
  for (const CppMcp::ToolDefinition &tool : parsed->tools) {
    values.push_back(tool.name);
  }
  return values;
}

std::optional<CppMcp::ToolDefinition> ToolsEventHelper::find(
    const ClientEvent &event, const std::string &name) {
  const std::optional<CppMcp::ListToolsResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return std::nullopt;
  }
  for (const CppMcp::ToolDefinition &tool : parsed->tools) {
    if (tool.name == name) {
      return tool;
    }
  }
  return std::nullopt;
}

std::optional<CppMcp::CallToolResult> ToolsEventHelper::callResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::ToolsCall))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::callToolResultFromJson(*result)
                            : std::nullopt;
}

bool ToolsEventHelper::isToolError(const ClientEvent &event) {
  const std::optional<CppMcp::CallToolResult> parsed = callResult(event);
  return parsed.has_value() && parsed->isError;
}

std::vector<std::string> ToolsEventHelper::textContent(
    const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::CallToolResult> parsed = callResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  for (const CppMcp::ContentBlock &block : parsed->content) {
    if (std::holds_alternative<CppMcp::TextContent>(block.value)) {
      values.push_back(std::get<CppMcp::TextContent>(block.value).text);
    }
  }
  return values;
}

}  // namespace CppMcpClient
