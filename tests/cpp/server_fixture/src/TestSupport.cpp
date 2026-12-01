// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "TestSupport.h"

std::string testJsonCompact(const jsoncons::json &value) {
  return CppMcp::dumpCompact(value);
}

std::string testJsonObject(const jsoncons::json &value) {
  return testJsonCompact(value);
}

jsoncons::json testParseJsonObject(const std::string &value) {
  return jsoncons::json::parse(value);
}

std::string testInflightKey(const std::string &stream_key,
                            const CppMcp::RequestId &request_id) {
  std::string id;
  if (std::holds_alternative<std::string>(request_id.value)) {
    id = std::get<std::string>(request_id.value);
  } else if (std::holds_alternative<std::int64_t>(request_id.value)) {
    id = std::to_string(std::get<std::int64_t>(request_id.value));
  } else {
    id = std::to_string(std::get<std::uint64_t>(request_id.value));
  }
  return stream_key + "::" + id;
}

int testGetInt(const jsoncons::json &value, int fallback) {
  return CppMcp::jsonValueToIntOr(value, fallback);
}

CppMcp::CallToolResult testToolOk(const jsoncons::json &structured,
                                  const std::string &text_override) {
  CppMcp::CallToolResult result;
  CppMcp::ContentBlock content;
  content.value = CppMcp::TextContent{
      text_override.empty() ? testJsonCompact(structured) : text_override,
      std::nullopt, std::nullopt};
  result.content.push_back(std::move(content));
  result.structuredContent_jsonval = testJsonCompact(structured);
  return result;
}

CppMcp::CallToolResult testToolError(const jsoncons::json &structured,
                                     const std::string &text) {
  CppMcp::CallToolResult result = testToolOk(structured, text);
  result.isError = true;
  return result;
}

CppMcp::ReadResourceResult testTextResourceResult(
    std::string uri, std::string text, std::optional<std::string> mime_type,
    CppMcp::CacheScope cache_scope) {
  CppMcp::ReadResourceResult result;
  CppMcp::ResourceContents contents;
  contents.value = CppMcp::TextResourceContents{
      std::move(uri), std::move(text), std::move(mime_type), std::nullopt};
  result.contents.push_back(std::move(contents));
  result.cacheScope = cache_scope;
  return result;
}
