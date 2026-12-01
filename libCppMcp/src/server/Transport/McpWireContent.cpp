// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPTransportDefines.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace CppMcpServer {

McpWireProtocol::ValidationResult
McpWireProtocol::validateOptionalMetaAndAnnotations(
    const jsoncons::json &value) {
  if (value.contains("annotations") &&
      !CppMcpServer::isValidMcpAnnotations(value["annotations"])) {
    return ValidationResult::invalid(
        "content annotations must match MCP Annotations");
  }
  if (value.contains(CppMcp::kKeyMeta) &&
      !value[CppMcp::kKeyMeta].is_object()) {
    return ValidationResult::invalid("content _meta must be an object");
  }
  return ValidationResult::valid();
}

McpWireProtocol::ValidationResult McpWireProtocol::validateContentBlock(
    const jsoncons::json &value) {
  if (!value.is_object() || !value.contains("type") ||
      !value["type"].is_string()) {
    return ValidationResult::invalid("content block must have string type");
  }
  auto optional = validateOptionalMetaAndAnnotations(value);
  if (!optional.isValid()) {
    return optional;
  }

  const std::string type = value["type"].as<std::string>();
  const auto parsed = CppMcp::parseContentType(type);
  if (!parsed) {
    return ValidationResult::invalid("unknown MCP content block type");
  }
  switch (*parsed) {
    case CppMcp::ContentType::Text:
      return value.contains("text") && value["text"].is_string()
                 ? ValidationResult::valid()
                 : ValidationResult::invalid(
                       "text content block requires string text");
    case CppMcp::ContentType::Image:
    case CppMcp::ContentType::Audio: {
      if (!value.contains("data") || !value["data"].is_string() ||
          !isValidBase64String(value["data"].as<std::string>())) {
        return ValidationResult::invalid(
            type + " content block requires base64 string data");
      }
      if (!value.contains("mimeType") || !value["mimeType"].is_string()) {
        return ValidationResult::invalid(
            type + " content block requires string mimeType");
      }
      return ValidationResult::valid();
    }
    case CppMcp::ContentType::ResourceLink: {
      if (!value.contains("uri") || !value["uri"].is_string()) {
        return ValidationResult::invalid("resource_link requires string uri");
      }
      if (!value.contains("name") || !value["name"].is_string()) {
        return ValidationResult::invalid("resource_link requires string name");
      }
      if (value.contains("title") && !value["title"].is_string()) {
        return ValidationResult::invalid(
            "resource_link title must be a string");
      }
      if (value.contains("description") && !value["description"].is_string()) {
        return ValidationResult::invalid(
            "resource_link description must be a string");
      }
      if (value.contains("mimeType") && !value["mimeType"].is_string()) {
        return ValidationResult::invalid(
            "resource_link mimeType must be a string");
      }
      if (value.contains("size") && !value["size"].is_uint64()) {
        return ValidationResult::invalid(
            "resource_link size must be a non-negative integer");
      }
      return ValidationResult::valid();
    }
    case CppMcp::ContentType::Resource: {
      if (!value.contains("resource") || !value["resource"].is_object()) {
        return ValidationResult::invalid(
            "embedded resource requires resource object");
      }
      const auto &resource = value["resource"];
      if (!resource.contains("uri") || !resource["uri"].is_string()) {
        return ValidationResult::invalid(
            "resource contents require string uri");
      }
      if (resource.contains("mimeType") && !resource["mimeType"].is_string()) {
        return ValidationResult::invalid("resource mimeType must be a string");
      }
      if (resource.contains(CppMcp::kKeyMeta) &&
          !resource[CppMcp::kKeyMeta].is_object()) {
        return ValidationResult::invalid("resource _meta must be an object");
      }
      const bool has_text =
          resource.contains("text") && resource["text"].is_string();
      const bool has_blob =
          resource.contains("blob") && resource["blob"].is_string() &&
          isValidBase64String(resource["blob"].as<std::string>());
      if (has_text == has_blob) {
        return ValidationResult::invalid(
            "resource contents require exactly one of text or blob");
      }
      return ValidationResult::valid();
    }
    case CppMcp::ContentType::ToolUse:
    case CppMcp::ContentType::ToolResult:
      return ValidationResult::invalid(
          "tool_use/tool_result blocks are valid only in sampling messages");
  }
  return ValidationResult::invalid("unknown MCP content block type");
}

bool McpWireProtocol::isContentBlock(const jsoncons::json &value) {
  return validateContentBlock(value).isValid();
}

bool McpWireProtocol::isValidBase64String(const std::string &s) {
  std::string decoded;
  return CppMcp::base64Decode(s, decoded);
}

}  // namespace CppMcpServer
