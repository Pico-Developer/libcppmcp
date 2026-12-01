// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Rpc/MCPJsonValidation.h"

#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"

#include "server/Rpc/RpcBase.h"
#include "server/Rpc/Tool.h"

#include <cassert>
#include <cmath>
#include <set>
#include <utility>

namespace CppMcpServer {

bool isValidMcpIcon(const jsoncons::json &icon) {
  if (!icon.is_object() || !icon.contains("src") || !icon["src"].is_string()) {
    return false;
  }
  if (!CppMcp::isValidUri(icon["src"].as<std::string>())) {
    return false;
  }
  if (icon.contains("mimeType") && !icon["mimeType"].is_string()) {
    return false;
  }
  if (icon.contains("sizes")) {
    if (!icon["sizes"].is_array()) {
      return false;
    }
    for (const auto &size : icon["sizes"].array_range()) {
      if (!size.is_string()) {
        return false;
      }
    }
  }
  if (icon.contains("theme")) {
    if (!icon["theme"].is_string()) {
      return false;
    }
    const std::string theme = icon["theme"].as<std::string>();
    if (theme != "light" && theme != "dark") {
      return false;
    }
  }
  return true;
}

bool isStringMap(const jsoncons::json &value) {
  if (!value.is_object()) {
    return false;
  }
  for (const auto &member : value.object_range()) {
    if (!member.value().is_string()) {
      return false;
    }
  }
  return true;
}

jsoncons::json annotationsToJson(const CppMcp::Annotations &annotations) {
  jsoncons::json result = jsoncons::json::object();
  if (!annotations.audience.empty()) {
    jsoncons::json audience = jsoncons::json::array();
    for (const auto role : annotations.audience) {
      audience.push_back(CppMcp::toString(role));
    }
    result["audience"] = std::move(audience);
  }
  if (annotations.priority.has_value() &&
      std::isfinite(*annotations.priority) && *annotations.priority >= 0.0 &&
      *annotations.priority <= 1.0) {
    result["priority"] = *annotations.priority;
  }
  if (annotations.lastModified.has_value() &&
      !annotations.lastModified->empty()) {
    result["lastModified"] = *annotations.lastModified;
  }
  return result;
}

jsoncons::json toolAnnotationsToJson(
    const CppMcp::ToolAnnotations &annotations) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (annotations.title.has_value() && !annotations.title->empty()) {
    result["title"] = *annotations.title;
  }
  if (annotations.readOnlyHint.has_value()) {
    result["readOnlyHint"] = *annotations.readOnlyHint;
  }
  if (annotations.destructiveHint.has_value()) {
    result["destructiveHint"] = *annotations.destructiveHint;
  }
  if (annotations.idempotentHint.has_value()) {
    result["idempotentHint"] = *annotations.idempotentHint;
  }
  if (annotations.openWorldHint.has_value()) {
    result["openWorldHint"] = *annotations.openWorldHint;
  }
  return result;
}

bool isValidMcpImplementation(const jsoncons::json &implementation) {
  if (!implementation.is_object()) {
    return false;
  }
  const jsoncons::json *name = CppMcp::findMember(implementation, "name");
  const jsoncons::json *version = CppMcp::findMember(implementation, "version");
  if (name == nullptr || !name->is_string() || version == nullptr ||
      !version->is_string()) {
    return false;
  }
  if (const jsoncons::json *description =
          CppMcp::findMember(implementation, "description");
      description != nullptr && !description->is_string()) {
    return false;
  }
  if (const jsoncons::json *title = CppMcp::findMember(implementation, "title");
      title != nullptr && !title->is_string()) {
    return false;
  }
  if (const jsoncons::json *website =
          CppMcp::findMember(implementation, "websiteUrl");
      website != nullptr) {
    if (!website->is_string() ||
        !CppMcp::isValidUri(website->as<std::string>())) {
      return false;
    }
  }
  if (const jsoncons::json *icons = CppMcp::findMember(implementation, "icons");
      icons != nullptr) {
    if (!icons->is_array()) {
      return false;
    }
    for (const auto &icon : icons->array_range()) {
      if (!isValidMcpIcon(icon)) {
        return false;
      }
    }
  }
  return true;
}

bool isValidRequestMetaObject(const jsoncons::json &meta) {
  if (!meta.is_object()) {
    return false;
  }
  for (const auto &member : meta.object_range()) {
    const std::string &key(member.key());
    const bool transport_metadata =
        key == CppMcp::kMetaPrincipal || key == CppMcp::kMetaGrantedScopes;
    if (!transport_metadata && !CppMcp::isValidMetaKey(key)) {
      return false;
    }
  }

  const jsoncons::json *protocol_version =
      CppMcp::findMember(meta, CppMcp::kMetaProtocolVersion);
  if (protocol_version == nullptr || !protocol_version->is_string()) {
    return false;
  }
  const jsoncons::json *client_capabilities =
      CppMcp::findMember(meta, CppMcp::kMetaClientCapabilities);
  if (client_capabilities == nullptr ||
      !CppMcp::clientCapabilitiesFromJson(*client_capabilities).has_value()) {
    return false;
  }
  if (const jsoncons::json *client_info =
          CppMcp::findMember(meta, CppMcp::kMetaClientInfo);
      client_info != nullptr && !isValidMcpImplementation(*client_info)) {
    return false;
  }
  if (const jsoncons::json *log_level =
          CppMcp::findMember(meta, CppMcp::kMetaLogLevel);
      log_level != nullptr &&
      (!log_level->is_string() ||
       !CppMcp::isValidLogLevel(log_level->as<std::string>()))) {
    return false;
  }
  if (const jsoncons::json *progress_token =
          CppMcp::findMember(meta, CppMcp::kKeyProgressToken);
      progress_token != nullptr && !CppMcp::isProgressToken(*progress_token)) {
    return false;
  }
  return true;
}

bool isValidMcpAnnotations(const jsoncons::json &annotations,
                           bool tool_annotations) {
  if (!annotations.is_object()) {
    return false;
  }
  if (annotations.contains("audience")) {
    if (!annotations["audience"].is_array()) {
      return false;
    }
    for (const auto &role : annotations["audience"].array_range()) {
      if (!role.is_string()) {
        return false;
      }
      const std::string value = role.as<std::string>();
      if (value != "user" && value != "assistant") {
        return false;
      }
    }
  }
  if (annotations.contains("priority")) {
    if (!annotations["priority"].is_number()) {
      return false;
    }
    const double priority = annotations["priority"].as<double>();
    if (!std::isfinite(priority) || priority < 0.0 || priority > 1.0) {
      return false;
    }
  }
  if (annotations.contains("lastModified") &&
      !annotations["lastModified"].is_string()) {
    return false;
  }
  if (!tool_annotations) {
    return true;
  }
  return (!annotations.contains("title") || annotations["title"].is_string()) &&
         (!annotations.contains("readOnlyHint") ||
          annotations["readOnlyHint"].is_bool()) &&
         (!annotations.contains("destructiveHint") ||
          annotations["destructiveHint"].is_bool()) &&
         (!annotations.contains("idempotentHint") ||
          annotations["idempotentHint"].is_bool()) &&
         (!annotations.contains("openWorldHint") ||
          annotations["openWorldHint"].is_bool());
}

bool isValidToolAnnotations(const jsoncons::json &annotations) {
  if (!annotations.is_object()) {
    return false;
  }
  static const std::set<std::string> kAllowed = {
      "title",          "readOnlyHint",  "destructiveHint",
      "idempotentHint", "openWorldHint",
  };
  for (const auto &member : annotations.object_range()) {
    if (kAllowed.find(std::string(member.key())) == kAllowed.end()) {
      return false;
    }
  }
  return isValidMcpAnnotations(annotations, true);
}

bool isValidToolName(const std::string &name) {
  if (name.empty() || name.size() > 128) {
    return false;
  }
  for (const unsigned char character : name) {
    const bool valid = (character >= 'A' && character <= 'Z') ||
                       (character >= 'a' && character <= 'z') ||
                       (character >= '0' && character <= '9') ||
                       character == '_' || character == '-' || character == '.';
    if (!valid) {
      return false;
    }
  }
  return true;
}

bool isReservedMetaPrefix(const std::string &key) {
  const std::string::size_type slash = key.rfind('/');
  if (slash == std::string::npos) {
    return false;
  }
  const std::string prefix = key.substr(0, slash);
  const std::string::size_type first_dot = prefix.find('.');
  if (first_dot == std::string::npos) {
    return false;
  }
  const std::string::size_type second_start = first_dot + 1;
  const std::string::size_type second_dot = prefix.find('.', second_start);
  const std::string second_label =
      prefix.substr(second_start, second_dot == std::string::npos
                                      ? std::string::npos
                                      : second_dot - second_start);
  return second_label == "modelcontextprotocol" || second_label == "mcp";
}

void appendCommonMetadata(jsoncons::json &out, const RpcBase &object) {
  const std::string &title = object.getTitle();
  if (!title.empty()) {
    out["title"] = title;
  }
  if (!object.getIcons().empty()) {
    out["icons"] = jsoncons::json::array();
    for (const CppMcp::Icon &icon : object.getIcons()) {
      const std::optional<jsoncons::json> converted = CppMcp::iconToJson(icon);
      if (converted.has_value()) {
        out["icons"].push_back(*converted);
      }
    }
  }
  if (object.getMetaJsonObj().has_value()) {
    const std::optional<jsoncons::json> converted =
        CppMcp::jsonObjToJson(*object.getMetaJsonObj());
    if (converted.has_value()) {
      out[CppMcp::kKeyMeta] = *converted;
    }
  }
}

}  // namespace CppMcpServer
