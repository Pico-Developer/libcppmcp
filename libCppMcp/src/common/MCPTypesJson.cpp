// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPTypesJson.h"

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"
#include "common/MRTR.h"

#include <cmath>
#include <set>
#include <utility>

namespace CppMcp {
namespace {

const std::set<std::string> kClientCapabilityKeys = {
    "roots", "sampling", "elicitation", "experimental", "extensions"};
const std::set<std::string> kServerCapabilityKeys = {
    "logging", "completions",  "prompts",   "resources",
    "tools",   "experimental", "extensions"};

bool hasBlockedKey(const std::map<std::string, std::string> &values_jsonval,
                   const std::set<std::string> &blocked) {
  for (const auto &entry : values_jsonval) {
    if (blocked.find(entry.first) != blocked.end()) {
      return true;
    }
  }
  return false;
}

bool appendJsonValues(jsoncons::json &target,
                      const std::map<std::string, std::string> &values_jsonval,
                      const std::set<std::string> &blocked = {}) {
  if (hasBlockedKey(values_jsonval, blocked)) {
    return false;
  }
  for (const auto &entry : values_jsonval) {
    const std::optional<jsoncons::json> parsed = jsonValToJson(entry.second);
    if (!parsed.has_value()) {
      return false;
    }
    target[entry.first] = *parsed;
  }
  return true;
}

bool appendJsonObjects(jsoncons::json &target,
                       const std::map<std::string, std::string> &values_jsonObj,
                       bool validate_extension_names = false) {
  for (const auto &entry : values_jsonObj) {
    if (validate_extension_names &&
        (entry.first.find('/') == std::string::npos ||
         !isValidMetaKey(entry.first))) {
      return false;
    }
    const std::optional<jsoncons::json> parsed = jsonObjToJson(entry.second);
    if (!parsed.has_value()) {
      return false;
    }
    target[entry.first] = *parsed;
  }
  return true;
}

std::optional<std::map<std::string, std::string>> parseJsonObjectMap(
    const jsoncons::json *value, bool validate_extension_names = false) {
  std::map<std::string, std::string> result;
  if (value == nullptr) {
    return result;
  }
  if (!value->is_object()) {
    return std::nullopt;
  }
  for (const auto &member : value->object_range()) {
    const std::string &key(member.key());
    if (!member.value().is_object() ||
        (validate_extension_names &&
         (key.find('/') == std::string::npos || !isValidMetaKey(key)))) {
      return std::nullopt;
    }
    result.emplace(key, jsonObjFromJson(member.value()));
  }
  return result;
}

std::optional<std::string> parseOptionalJsonObject(const jsoncons::json &value,
                                                   const char *key) {
  const jsoncons::json *member = findMember(value, key);
  if (member == nullptr) {
    return std::optional<std::string>();
  }
  if (!member->is_object()) {
    return std::nullopt;
  }
  return jsonObjFromJson(*member);
}

bool appendOptionalJsonObject(jsoncons::json &target, const char *key,
                              const std::optional<std::string> &value_jsonObj) {
  if (!value_jsonObj.has_value()) {
    return true;
  }
  const std::optional<jsoncons::json> parsed = jsonObjToJson(*value_jsonObj);
  if (!parsed.has_value()) {
    return false;
  }
  target[key] = *parsed;
  return true;
}

bool isValidMetaObject(const jsoncons::json &value) {
  if (!value.is_object()) {
    return false;
  }
  for (const auto &member : value.object_range()) {
    if (!isValidMetaKey(std::string(member.key()))) {
      return false;
    }
  }
  return true;
}

std::optional<std::string> parseOptionalString(const jsoncons::json &value,
                                               const char *key, bool &valid) {
  const jsoncons::json *member = findMember(value, key);
  if (member == nullptr) {
    return std::nullopt;
  }
  if (!member->is_string()) {
    valid = false;
    return std::nullopt;
  }
  return member->as<std::string>();
}

std::optional<std::string> parseMeta(const jsoncons::json &value, bool &valid) {
  const jsoncons::json *meta = findMember(value, kKeyMeta);
  if (meta == nullptr) {
    return std::nullopt;
  }
  if (!isValidMetaObject(*meta)) {
    valid = false;
    return std::nullopt;
  }
  return jsonObjFromJson(*meta);
}

bool appendMeta(jsoncons::json &target,
                const std::optional<std::string> &meta_jsonObj) {
  if (!meta_jsonObj.has_value()) {
    return true;
  }
  const std::optional<jsoncons::json> parsed = jsonObjToJson(*meta_jsonObj);
  if (!parsed.has_value() || !isValidMetaObject(*parsed)) {
    return false;
  }
  target[kKeyMeta] = *parsed;
  return true;
}

std::optional<MessageRole> roleFromString(const std::string &value) {
  return parseMessageRole(value);
}

std::optional<IconTheme> iconThemeFromString(const std::string &value) {
  if (value == "light") {
    return IconTheme::Light;
  }
  if (value == "dark") {
    return IconTheme::Dark;
  }
  return std::nullopt;
}

const char *iconThemeToString(IconTheme theme) {
  switch (theme) {
    case IconTheme::Light:
      return "light";
    case IconTheme::Dark:
      return "dark";
  }
  return "";
}

std::optional<jsoncons::json> textResourceContentsToJson(
    const TextResourceContents &contents) {
  if (!isValidUri(contents.uri)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["uri"] = contents.uri;
  result["text"] = contents.text;
  if (contents.mimeType.has_value()) {
    result["mimeType"] = *contents.mimeType;
  }
  if (!appendMeta(result, contents.meta_jsonObj)) {
    return std::nullopt;
  }
  return result;
}

std::optional<jsoncons::json> blobResourceContentsToJson(
    const BlobResourceContents &contents) {
  std::string decoded;
  if (!isValidUri(contents.uri) || !base64Decode(contents.blob, decoded)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["uri"] = contents.uri;
  result["blob"] = contents.blob;
  if (contents.mimeType.has_value()) {
    result["mimeType"] = *contents.mimeType;
  }
  if (!appendMeta(result, contents.meta_jsonObj)) {
    return std::nullopt;
  }
  return result;
}

std::optional<TextResourceContents> textResourceContentsFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *uri = findMember(value, "uri");
  const jsoncons::json *text = findMember(value, "text");
  if (uri == nullptr || !uri->is_string() ||
      !isValidUri(uri->as<std::string>()) || text == nullptr ||
      !text->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  TextResourceContents result;
  result.uri = uri->as<std::string>();
  result.text = text->as<std::string>();
  result.mimeType = parseOptionalString(value, "mimeType", valid);
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<TextResourceContents>(std::move(result))
               : std::nullopt;
}

std::optional<BlobResourceContents> blobResourceContentsFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *uri = findMember(value, "uri");
  const jsoncons::json *blob = findMember(value, "blob");
  std::string decoded;
  if (uri == nullptr || !uri->is_string() ||
      !isValidUri(uri->as<std::string>()) || blob == nullptr ||
      !blob->is_string() || !base64Decode(blob->as<std::string>(), decoded)) {
    return std::nullopt;
  }
  bool valid = true;
  BlobResourceContents result;
  result.uri = uri->as<std::string>();
  result.blob = blob->as<std::string>();
  result.mimeType = parseOptionalString(value, "mimeType", valid);
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<BlobResourceContents>(std::move(result))
               : std::nullopt;
}

std::optional<jsoncons::json> resourceLinkToJson(const ResourceLink &link) {
  if (!isValidUri(link.uri)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["type"] = "resource_link";
  result["name"] = link.name;
  result["uri"] = link.uri;
  if (link.title.has_value()) {
    result["title"] = *link.title;
  }
  if (link.description.has_value()) {
    result["description"] = *link.description;
  }
  if (link.mimeType.has_value()) {
    result["mimeType"] = *link.mimeType;
  }
  if (link.size.has_value()) {
    result["size"] = *link.size;
  }
  if (!link.icons.empty()) {
    result["icons"] = jsoncons::json::array();
    for (const Icon &icon : link.icons) {
      const std::optional<jsoncons::json> serialized = iconToJson(icon);
      if (!serialized.has_value()) {
        return std::nullopt;
      }
      result["icons"].push_back(*serialized);
    }
  }
  if (link.annotations.has_value()) {
    const std::optional<jsoncons::json> serialized =
        annotationsToJson(*link.annotations);
    if (!serialized.has_value()) {
      return std::nullopt;
    }
    result["annotations"] = *serialized;
  }
  if (!appendMeta(result, link.meta_jsonObj)) {
    return std::nullopt;
  }
  return result;
}

std::optional<ResourceLink> resourceLinkFromJson(const jsoncons::json &value) {
  if (!value.is_object() || value.get_value_or<std::string>(
                                "type", std::string()) != "resource_link") {
    return std::nullopt;
  }
  const jsoncons::json *name = findMember(value, "name");
  const jsoncons::json *uri = findMember(value, "uri");
  if (name == nullptr || !name->is_string() || uri == nullptr ||
      !uri->is_string() || !isValidUri(uri->as<std::string>())) {
    return std::nullopt;
  }
  bool valid = true;
  ResourceLink result;
  result.name = name->as<std::string>();
  result.uri = uri->as<std::string>();
  result.title = parseOptionalString(value, "title", valid);
  result.description = parseOptionalString(value, "description", valid);
  result.mimeType = parseOptionalString(value, "mimeType", valid);
  if (const jsoncons::json *size = findMember(value, "size")) {
    if (!size->is_uint64()) {
      return std::nullopt;
    }
    result.size = size->as<std::uint64_t>();
  }
  if (const jsoncons::json *icons = findMember(value, "icons")) {
    if (!icons->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &icon_value : icons->array_range()) {
      const std::optional<Icon> icon = iconFromJson(icon_value);
      if (!icon.has_value()) {
        return std::nullopt;
      }
      result.icons.push_back(*icon);
    }
  }
  if (const jsoncons::json *annotations = findMember(value, "annotations")) {
    result.annotations = annotationsFromJson(*annotations);
    if (!result.annotations.has_value()) {
      return std::nullopt;
    }
  }
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<ResourceLink>(std::move(result)) : std::nullopt;
}

std::optional<jsoncons::json> embeddedResourceToJson(
    const EmbeddedResource &embedded) {
  const std::optional<jsoncons::json> resource =
      resourceContentsToJson(embedded.resource);
  if (!resource.has_value()) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["type"] = "resource";
  result["resource"] = *resource;
  if (embedded.annotations.has_value()) {
    const std::optional<jsoncons::json> serialized =
        annotationsToJson(*embedded.annotations);
    if (!serialized.has_value()) {
      return std::nullopt;
    }
    result["annotations"] = *serialized;
  }
  if (!appendMeta(result, embedded.meta_jsonObj)) {
    return std::nullopt;
  }
  return result;
}

std::optional<EmbeddedResource> embeddedResourceFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() ||
      value.get_value_or<std::string>("type", std::string()) != "resource") {
    return std::nullopt;
  }
  const jsoncons::json *resource = findMember(value, "resource");
  if (resource == nullptr) {
    return std::nullopt;
  }
  const std::optional<ResourceContents> contents =
      resourceContentsFromJson(*resource);
  if (!contents.has_value()) {
    return std::nullopt;
  }
  bool valid = true;
  EmbeddedResource result;
  result.resource = *contents;
  if (const jsoncons::json *annotations = findMember(value, "annotations")) {
    result.annotations = annotationsFromJson(*annotations);
    if (!result.annotations.has_value()) {
      return std::nullopt;
    }
  }
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<EmbeddedResource>(std::move(result))
               : std::nullopt;
}

}  // namespace

std::optional<jsoncons::json> jsonValToJson(const std::string &value_jsonval) {
  return parseJson(value_jsonval);
}

std::optional<jsoncons::json> jsonObjToJson(const std::string &value_jsonObj) {
  std::optional<jsoncons::json> parsed = parseJson(value_jsonObj);
  if (!parsed.has_value() || !parsed->is_object()) {
    return std::nullopt;
  }
  return parsed;
}

std::string jsonValFromJson(const jsoncons::json &value) {
  return dumpCompact(value);
}

std::string jsonObjFromJson(const jsoncons::json &value) {
  return dumpCompact(value);
}

jsoncons::json requestIdToJson(const RequestId &id) {
  if (std::holds_alternative<std::int64_t>(id.value)) {
    return jsoncons::json(std::get<std::int64_t>(id.value));
  }
  if (std::holds_alternative<std::uint64_t>(id.value)) {
    return jsoncons::json(std::get<std::uint64_t>(id.value));
  }
  return jsoncons::json(std::get<std::string>(id.value));
}

std::optional<RequestId> requestIdFromJson(const jsoncons::json &value) {
  RequestId result;
  if (value.is_uint64()) {
    result.value = value.as<std::uint64_t>();
    return result;
  }
  if (value.is_int64()) {
    result.value = value.as<std::int64_t>();
    return result;
  }
  if (value.is_string()) {
    result.value = value.as<std::string>();
    return result;
  }
  return std::nullopt;
}

jsoncons::json progressTokenToJson(const ProgressToken &token) {
  RequestId id;
  id.value = token.value;
  return requestIdToJson(id);
}

std::optional<ProgressToken> progressTokenFromJson(
    const jsoncons::json &value) {
  const std::optional<RequestId> id = requestIdFromJson(value);
  if (!id.has_value()) {
    return std::nullopt;
  }
  ProgressToken token;
  token.value = id->value;
  return token;
}

std::optional<jsoncons::json> annotationsToJson(
    const Annotations &annotations) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (!annotations.audience.empty()) {
    result["audience"] = jsoncons::json::array();
    for (MessageRole role : annotations.audience) {
      const char *serialized = toString(role);
      if (serialized[0] == '\0') {
        return std::nullopt;
      }
      result["audience"].push_back(serialized);
    }
  }
  if (annotations.priority.has_value()) {
    if (!std::isfinite(*annotations.priority) || *annotations.priority < 0.0 ||
        *annotations.priority > 1.0) {
      return std::nullopt;
    }
    result["priority"] = *annotations.priority;
  }
  if (annotations.lastModified.has_value()) {
    result["lastModified"] = *annotations.lastModified;
  }
  return result;
}

std::optional<Annotations> annotationsFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  Annotations result;
  if (const jsoncons::json *audience = findMember(value, "audience")) {
    if (!audience->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &entry : audience->array_range()) {
      if (!entry.is_string()) {
        return std::nullopt;
      }
      const std::optional<MessageRole> role =
          roleFromString(entry.as<std::string>());
      if (!role.has_value()) {
        return std::nullopt;
      }
      result.audience.push_back(*role);
    }
  }
  if (const jsoncons::json *priority = findMember(value, "priority")) {
    if (!priority->is_number()) {
      return std::nullopt;
    }
    const double parsed = priority->as<double>();
    if (!std::isfinite(parsed) || parsed < 0.0 || parsed > 1.0) {
      return std::nullopt;
    }
    result.priority = parsed;
  }
  bool valid = true;
  result.lastModified = parseOptionalString(value, "lastModified", valid);
  return valid ? std::optional<Annotations>(std::move(result)) : std::nullopt;
}

std::optional<jsoncons::json> iconToJson(const Icon &icon) {
  if (!isValidUri(icon.src)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["src"] = icon.src;
  if (icon.mimeType.has_value()) {
    result["mimeType"] = *icon.mimeType;
  }
  if (!icon.sizes.empty()) {
    result["sizes"] = icon.sizes;
  }
  if (icon.theme.has_value()) {
    const char *theme = iconThemeToString(*icon.theme);
    if (theme[0] == '\0') {
      return std::nullopt;
    }
    result["theme"] = theme;
  }
  return result;
}

std::optional<Icon> iconFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *src = findMember(value, "src");
  if (src == nullptr || !src->is_string() ||
      !isValidUri(src->as<std::string>())) {
    return std::nullopt;
  }
  bool valid = true;
  Icon result;
  result.src = src->as<std::string>();
  result.mimeType = parseOptionalString(value, "mimeType", valid);
  if (const jsoncons::json *sizes = findMember(value, "sizes")) {
    if (!sizes->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &size : sizes->array_range()) {
      if (!size.is_string()) {
        return std::nullopt;
      }
      result.sizes.push_back(size.as<std::string>());
    }
  }
  if (const jsoncons::json *theme = findMember(value, "theme")) {
    if (!theme->is_string()) {
      return std::nullopt;
    }
    result.theme = iconThemeFromString(theme->as<std::string>());
    if (!result.theme.has_value()) {
      return std::nullopt;
    }
  }
  return valid ? std::optional<Icon>(std::move(result)) : std::nullopt;
}

std::optional<jsoncons::json> implementationToJson(
    const Implementation &implementation) {
  if (implementation.websiteUrl.has_value() &&
      !isValidUri(*implementation.websiteUrl)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["name"] = implementation.name;
  result["version"] = implementation.version;
  if (implementation.title.has_value()) {
    result["title"] = *implementation.title;
  }
  if (implementation.description.has_value()) {
    result["description"] = *implementation.description;
  }
  if (implementation.websiteUrl.has_value()) {
    result["websiteUrl"] = *implementation.websiteUrl;
  }
  if (!implementation.icons.empty()) {
    result["icons"] = jsoncons::json::array();
    for (const Icon &icon : implementation.icons) {
      const std::optional<jsoncons::json> serialized = iconToJson(icon);
      if (!serialized.has_value()) {
        return std::nullopt;
      }
      result["icons"].push_back(*serialized);
    }
  }
  return result;
}

std::optional<Implementation> implementationFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *name = findMember(value, "name");
  const jsoncons::json *version = findMember(value, "version");
  if (name == nullptr || !name->is_string() || version == nullptr ||
      !version->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  Implementation result;
  result.name = name->as<std::string>();
  result.version = version->as<std::string>();
  result.title = parseOptionalString(value, "title", valid);
  result.description = parseOptionalString(value, "description", valid);
  result.websiteUrl = parseOptionalString(value, "websiteUrl", valid);
  if (result.websiteUrl.has_value() && !isValidUri(*result.websiteUrl)) {
    return std::nullopt;
  }
  if (const jsoncons::json *icons = findMember(value, "icons")) {
    if (!icons->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &icon_value : icons->array_range()) {
      const std::optional<Icon> icon = iconFromJson(icon_value);
      if (!icon.has_value()) {
        return std::nullopt;
      }
      result.icons.push_back(*icon);
    }
  }
  return valid ? std::optional<Implementation>(std::move(result))
               : std::nullopt;
}

std::optional<jsoncons::json> clientCapabilitiesToJson(
    const ClientCapabilities &capabilities) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (capabilities.roots_jsonObj.has_value() &&
      !appendOptionalJsonObject(result, "roots", capabilities.roots_jsonObj)) {
    return std::nullopt;
  }
  if (capabilities.sampling.has_value()) {
    jsoncons::json sampling(jsoncons::json_object_arg);
    if (!appendOptionalJsonObject(sampling, "context",
                                  capabilities.sampling->context_jsonObj) ||
        !appendOptionalJsonObject(sampling, "tools",
                                  capabilities.sampling->tools_jsonObj) ||
        !appendJsonValues(sampling, capabilities.sampling->additional_jsonval,
                          {"context", "tools"})) {
      return std::nullopt;
    }
    result["sampling"] = std::move(sampling);
  }
  if (capabilities.elicitation.has_value()) {
    if (!capabilities.supportsFormElicitation() &&
        !capabilities.supportsUrlElicitation()) {
      return std::nullopt;
    }
    jsoncons::json elicitation(jsoncons::json_object_arg);
    if (!appendOptionalJsonObject(elicitation, "form",
                                  capabilities.elicitation->form_jsonObj) ||
        !appendOptionalJsonObject(elicitation, "url",
                                  capabilities.elicitation->url_jsonObj) ||
        !appendJsonValues(elicitation,
                          capabilities.elicitation->additional_jsonval,
                          {"form", "url"})) {
      return std::nullopt;
    }
    result["elicitation"] = std::move(elicitation);
  }
  if (!capabilities.experimental_jsonObj.empty()) {
    result["experimental"] = jsoncons::json::object();
    if (!appendJsonObjects(result["experimental"],
                           capabilities.experimental_jsonObj)) {
      return std::nullopt;
    }
  }
  if (!capabilities.extensions_jsonObj.empty()) {
    result["extensions"] = jsoncons::json::object();
    if (!appendJsonObjects(result["extensions"],
                           capabilities.extensions_jsonObj, true)) {
      return std::nullopt;
    }
  }
  if (!appendJsonValues(result, capabilities.additional_jsonval,
                        kClientCapabilityKeys)) {
    return std::nullopt;
  }
  return result;
}

std::optional<ClientCapabilities> clientCapabilitiesFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  ClientCapabilities result;
  if (const jsoncons::json *roots = findMember(value, "roots")) {
    if (!roots->is_object()) {
      return std::nullopt;
    }
    result.roots_jsonObj = jsonObjFromJson(*roots);
  }
  if (const jsoncons::json *sampling = findMember(value, "sampling")) {
    if (!sampling->is_object()) {
      return std::nullopt;
    }
    ClientSamplingCapabilities parsed;
    const std::optional<std::string> context_jsonObj =
        parseOptionalJsonObject(*sampling, "context");
    const std::optional<std::string> tools_jsonObj =
        parseOptionalJsonObject(*sampling, "tools");
    if ((sampling->contains("context") && !context_jsonObj.has_value()) ||
        (sampling->contains("tools") && !tools_jsonObj.has_value())) {
      return std::nullopt;
    }
    parsed.context_jsonObj = context_jsonObj;
    parsed.tools_jsonObj = tools_jsonObj;
    for (const auto &member : sampling->object_range()) {
      if (member.key() != "context" && member.key() != "tools") {
        parsed.additional_jsonval.emplace(std::string(member.key()),
                                          jsonValFromJson(member.value()));
      }
    }
    result.sampling = std::move(parsed);
  }
  if (const jsoncons::json *elicitation = findMember(value, "elicitation")) {
    if (!elicitation->is_object()) {
      return std::nullopt;
    }
    ClientElicitationCapabilities parsed;
    const std::optional<std::string> form_jsonObj =
        parseOptionalJsonObject(*elicitation, "form");
    const std::optional<std::string> url_jsonObj =
        parseOptionalJsonObject(*elicitation, "url");
    if ((elicitation->contains("form") && !form_jsonObj.has_value()) ||
        (elicitation->contains("url") && !url_jsonObj.has_value())) {
      return std::nullopt;
    }
    parsed.form_jsonObj = form_jsonObj;
    parsed.url_jsonObj = url_jsonObj;
    for (const auto &member : elicitation->object_range()) {
      if (member.key() != "form" && member.key() != "url") {
        parsed.additional_jsonval.emplace(std::string(member.key()),
                                          jsonValFromJson(member.value()));
      }
    }
    if (!parsed.form_jsonObj.has_value() && !parsed.url_jsonObj.has_value() &&
        !parsed.additional_jsonval.empty()) {
      return std::nullopt;
    }
    result.elicitation = std::move(parsed);
  }
  const std::optional<std::map<std::string, std::string>> experimental_jsonObj =
      parseJsonObjectMap(findMember(value, "experimental"));
  const std::optional<std::map<std::string, std::string>> extensions_jsonObj =
      parseJsonObjectMap(findMember(value, "extensions"), true);
  if (!experimental_jsonObj.has_value() || !extensions_jsonObj.has_value()) {
    return std::nullopt;
  }
  result.experimental_jsonObj = *experimental_jsonObj;
  result.extensions_jsonObj = *extensions_jsonObj;
  for (const auto &member : value.object_range()) {
    const std::string &key(member.key());
    if (kClientCapabilityKeys.find(key) == kClientCapabilityKeys.end()) {
      result.additional_jsonval.emplace(key, jsonValFromJson(member.value()));
    }
  }
  return result;
}

std::optional<jsoncons::json> serverCapabilitiesToJson(
    const ServerCapabilities &capabilities) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (!appendOptionalJsonObject(result, "logging",
                                capabilities.logging_jsonObj) ||
      !appendOptionalJsonObject(result, "completions",
                                capabilities.completions_jsonObj)) {
    return std::nullopt;
  }
  if (capabilities.prompts.has_value()) {
    jsoncons::json prompts(jsoncons::json_object_arg);
    if (capabilities.prompts->listChanged.has_value()) {
      prompts["listChanged"] = *capabilities.prompts->listChanged;
    }
    if (!appendJsonValues(prompts, capabilities.prompts->additional_jsonval,
                          {"listChanged"})) {
      return std::nullopt;
    }
    result["prompts"] = std::move(prompts);
  }
  if (capabilities.resources.has_value()) {
    jsoncons::json resources(jsoncons::json_object_arg);
    if (capabilities.resources->subscribe.has_value()) {
      resources["subscribe"] = *capabilities.resources->subscribe;
    }
    if (capabilities.resources->listChanged.has_value()) {
      resources["listChanged"] = *capabilities.resources->listChanged;
    }
    if (!appendJsonValues(resources, capabilities.resources->additional_jsonval,
                          {"subscribe", "listChanged"})) {
      return std::nullopt;
    }
    result["resources"] = std::move(resources);
  }
  if (capabilities.tools.has_value()) {
    jsoncons::json tools(jsoncons::json_object_arg);
    if (capabilities.tools->listChanged.has_value()) {
      tools["listChanged"] = *capabilities.tools->listChanged;
    }
    if (!appendJsonValues(tools, capabilities.tools->additional_jsonval,
                          {"listChanged"})) {
      return std::nullopt;
    }
    result["tools"] = std::move(tools);
  }
  if (!capabilities.experimental_jsonObj.empty()) {
    result["experimental"] = jsoncons::json::object();
    if (!appendJsonObjects(result["experimental"],
                           capabilities.experimental_jsonObj)) {
      return std::nullopt;
    }
  }
  if (!capabilities.extensions_jsonObj.empty()) {
    result["extensions"] = jsoncons::json::object();
    if (!appendJsonObjects(result["extensions"],
                           capabilities.extensions_jsonObj, true)) {
      return std::nullopt;
    }
  }
  if (!appendJsonValues(result, capabilities.additional_jsonval,
                        kServerCapabilityKeys)) {
    return std::nullopt;
  }
  return result;
}

std::optional<ServerCapabilities> serverCapabilitiesFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  ServerCapabilities result;
  const std::optional<std::string> logging_jsonObj =
      parseOptionalJsonObject(value, "logging");
  const std::optional<std::string> completions_jsonObj =
      parseOptionalJsonObject(value, "completions");
  if ((value.contains("logging") && !logging_jsonObj.has_value()) ||
      (value.contains("completions") && !completions_jsonObj.has_value())) {
    return std::nullopt;
  }
  result.logging_jsonObj = logging_jsonObj;
  result.completions_jsonObj = completions_jsonObj;
  if (const jsoncons::json *prompts = findMember(value, "prompts")) {
    if (!prompts->is_object()) {
      return std::nullopt;
    }
    ListChangedCapability parsed;
    if (const jsoncons::json *list_changed =
            findMember(*prompts, "listChanged")) {
      if (!list_changed->is_bool()) {
        return std::nullopt;
      }
      parsed.listChanged = list_changed->as<bool>();
    }
    for (const auto &member : prompts->object_range()) {
      if (member.key() != "listChanged") {
        parsed.additional_jsonval.emplace(std::string(member.key()),
                                          jsonValFromJson(member.value()));
      }
    }
    result.prompts = std::move(parsed);
  }
  if (const jsoncons::json *resources = findMember(value, "resources")) {
    if (!resources->is_object()) {
      return std::nullopt;
    }
    ResourceCapability parsed;
    for (const char *key : {"subscribe", "listChanged"}) {
      if (const jsoncons::json *flag = findMember(*resources, key)) {
        if (!flag->is_bool()) {
          return std::nullopt;
        }
        if (std::string(key) == "subscribe") {
          parsed.subscribe = flag->as<bool>();
        } else {
          parsed.listChanged = flag->as<bool>();
        }
      }
    }
    for (const auto &member : resources->object_range()) {
      if (member.key() != "subscribe" && member.key() != "listChanged") {
        parsed.additional_jsonval.emplace(std::string(member.key()),
                                          jsonValFromJson(member.value()));
      }
    }
    result.resources = std::move(parsed);
  }
  if (const jsoncons::json *tools = findMember(value, "tools")) {
    if (!tools->is_object()) {
      return std::nullopt;
    }
    ListChangedCapability parsed;
    if (const jsoncons::json *list_changed =
            findMember(*tools, "listChanged")) {
      if (!list_changed->is_bool()) {
        return std::nullopt;
      }
      parsed.listChanged = list_changed->as<bool>();
    }
    for (const auto &member : tools->object_range()) {
      if (member.key() != "listChanged") {
        parsed.additional_jsonval.emplace(std::string(member.key()),
                                          jsonValFromJson(member.value()));
      }
    }
    result.tools = std::move(parsed);
  }
  const std::optional<std::map<std::string, std::string>> experimental_jsonObj =
      parseJsonObjectMap(findMember(value, "experimental"));
  const std::optional<std::map<std::string, std::string>> extensions_jsonObj =
      parseJsonObjectMap(findMember(value, "extensions"), true);
  if (!experimental_jsonObj.has_value() || !extensions_jsonObj.has_value()) {
    return std::nullopt;
  }
  result.experimental_jsonObj = *experimental_jsonObj;
  result.extensions_jsonObj = *extensions_jsonObj;
  for (const auto &member : value.object_range()) {
    const std::string &key(member.key());
    if (kServerCapabilityKeys.find(key) == kServerCapabilityKeys.end()) {
      result.additional_jsonval.emplace(key, jsonValFromJson(member.value()));
    }
  }
  return result;
}

std::optional<jsoncons::json> inputRequiredResultToJson(
    const InputRequiredResult &result, const ClientCapabilities &capabilities) {
  if (result.inputRequests.empty() && !result.requestState.has_value()) {
    return std::nullopt;
  }

  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyResultType] = kResultTypeInputRequired;
  if (!result.inputRequests.empty()) {
    serialized[kKeyInputRequests] = jsoncons::json::object();
    for (const auto &entry : result.inputRequests) {
      if (entry.first.empty()) {
        return std::nullopt;
      }
      const std::optional<jsoncons::json> request =
          inputRequestToJson(entry.second);
      if (!request.has_value()) {
        return std::nullopt;
      }
      const bool sampling =
          std::holds_alternative<CreateMessageRequest>(entry.second.value);
      const bool elicitation =
          std::holds_alternative<ElicitRequest>(entry.second.value);
      const bool roots =
          std::holds_alternative<ListRootsRequest>(entry.second.value);
      const ElicitRequest *elicitation_request =
          elicitation ? &std::get<ElicitRequest>(entry.second.value) : nullptr;
      if ((sampling && !capabilities.supportsSampling()) ||
          (elicitation && !capabilities.supportsElicitation()) ||
          (elicitation_request != nullptr &&
           elicitation_request->mode == ElicitationMode::Form &&
           !capabilities.supportsFormElicitation()) ||
          (elicitation_request != nullptr &&
           elicitation_request->mode == ElicitationMode::Url &&
           !capabilities.supportsUrlElicitation()) ||
          (roots && !capabilities.supportsRoots())) {
        return std::nullopt;
      }
      serialized[kKeyInputRequests][entry.first] = *request;
    }
  }
  if (result.requestState.has_value()) {
    serialized[kKeyRequestState] = *result.requestState;
  }
  if (!appendMeta(serialized, result.meta_jsonObj)) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<jsoncons::json> completionResultToJson(
    const CompletionResult &result) {
  if (result.values.size() > kMaxCompletionValues) {
    return std::nullopt;
  }

  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyResultType] = kResultTypeComplete;
  serialized["completion"]["values"] = jsoncons::json::array();
  for (const std::string &value : result.values) {
    serialized["completion"]["values"].push_back(value);
  }
  if (result.total.has_value()) {
    if (*result.total < 0 ||
        *result.total < static_cast<std::int64_t>(result.values.size())) {
      return std::nullopt;
    }
    serialized["completion"]["total"] = *result.total;
  }
  if (result.hasMore.has_value()) {
    serialized["completion"]["hasMore"] = *result.hasMore;
  }
  if (!appendMeta(serialized, result.meta_jsonObj)) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<jsoncons::json> contentBlockToJson(const ContentBlock &content) {
  if (std::holds_alternative<TextContent>(content.value)) {
    const TextContent &text = std::get<TextContent>(content.value);
    jsoncons::json result(jsoncons::json_object_arg);
    result["type"] = "text";
    result["text"] = text.text;
    if (text.annotations.has_value()) {
      const std::optional<jsoncons::json> annotations =
          annotationsToJson(*text.annotations);
      if (!annotations.has_value()) {
        return std::nullopt;
      }
      result["annotations"] = *annotations;
    }
    return appendMeta(result, text.meta_jsonObj)
               ? std::optional<jsoncons::json>(std::move(result))
               : std::nullopt;
  }
  if (std::holds_alternative<ImageContent>(content.value)) {
    const ImageContent &image = std::get<ImageContent>(content.value);
    std::string decoded;
    if (!base64Decode(image.data, decoded) || image.mimeType.empty()) {
      return std::nullopt;
    }
    jsoncons::json result(jsoncons::json_object_arg);
    result["type"] = "image";
    result["data"] = image.data;
    result["mimeType"] = image.mimeType;
    if (image.annotations.has_value()) {
      const std::optional<jsoncons::json> annotations =
          annotationsToJson(*image.annotations);
      if (!annotations.has_value()) {
        return std::nullopt;
      }
      result["annotations"] = *annotations;
    }
    return appendMeta(result, image.meta_jsonObj)
               ? std::optional<jsoncons::json>(std::move(result))
               : std::nullopt;
  }
  if (std::holds_alternative<AudioContent>(content.value)) {
    const AudioContent &audio = std::get<AudioContent>(content.value);
    std::string decoded;
    if (!base64Decode(audio.data, decoded) || audio.mimeType.empty()) {
      return std::nullopt;
    }
    jsoncons::json result(jsoncons::json_object_arg);
    result["type"] = "audio";
    result["data"] = audio.data;
    result["mimeType"] = audio.mimeType;
    if (audio.annotations.has_value()) {
      const std::optional<jsoncons::json> annotations =
          annotationsToJson(*audio.annotations);
      if (!annotations.has_value()) {
        return std::nullopt;
      }
      result["annotations"] = *annotations;
    }
    return appendMeta(result, audio.meta_jsonObj)
               ? std::optional<jsoncons::json>(std::move(result))
               : std::nullopt;
  }
  if (std::holds_alternative<ResourceLink>(content.value)) {
    return resourceLinkToJson(std::get<ResourceLink>(content.value));
  }
  return embeddedResourceToJson(std::get<EmbeddedResource>(content.value));
}

std::optional<ContentBlock> contentBlockFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *type = findMember(value, "type");
  if (type == nullptr || !type->is_string()) {
    return std::nullopt;
  }
  const std::string kind = type->as<std::string>();
  bool valid = true;
  ContentBlock result;
  if (kind == "text") {
    const jsoncons::json *text = findMember(value, "text");
    if (text == nullptr || !text->is_string()) {
      return std::nullopt;
    }
    TextContent parsed;
    parsed.text = text->as<std::string>();
    if (const jsoncons::json *annotations = findMember(value, "annotations")) {
      parsed.annotations = annotationsFromJson(*annotations);
      if (!parsed.annotations.has_value()) {
        return std::nullopt;
      }
    }
    parsed.meta_jsonObj = parseMeta(value, valid);
    if (!valid) {
      return std::nullopt;
    }
    result.value = std::move(parsed);
    return result;
  }
  if (kind == "image" || kind == "audio") {
    const jsoncons::json *data = findMember(value, "data");
    const jsoncons::json *mime_type = findMember(value, "mimeType");
    std::string decoded;
    if (data == nullptr || !data->is_string() ||
        !base64Decode(data->as<std::string>(), decoded) ||
        mime_type == nullptr || !mime_type->is_string()) {
      return std::nullopt;
    }
    if (kind == "image") {
      ImageContent parsed;
      parsed.data = data->as<std::string>();
      parsed.mimeType = mime_type->as<std::string>();
      if (const jsoncons::json *annotations =
              findMember(value, "annotations")) {
        parsed.annotations = annotationsFromJson(*annotations);
        if (!parsed.annotations.has_value()) {
          return std::nullopt;
        }
      }
      parsed.meta_jsonObj = parseMeta(value, valid);
      if (!valid) {
        return std::nullopt;
      }
      result.value = std::move(parsed);
      return result;
    }
    AudioContent parsed;
    parsed.data = data->as<std::string>();
    parsed.mimeType = mime_type->as<std::string>();
    if (const jsoncons::json *annotations = findMember(value, "annotations")) {
      parsed.annotations = annotationsFromJson(*annotations);
      if (!parsed.annotations.has_value()) {
        return std::nullopt;
      }
    }
    parsed.meta_jsonObj = parseMeta(value, valid);
    if (!valid) {
      return std::nullopt;
    }
    result.value = std::move(parsed);
    return result;
  }
  if (kind == "resource_link") {
    const std::optional<ResourceLink> parsed = resourceLinkFromJson(value);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.value = *parsed;
    return result;
  }
  if (kind == "resource") {
    const std::optional<EmbeddedResource> parsed =
        embeddedResourceFromJson(value);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.value = *parsed;
    return result;
  }
  return std::nullopt;
}

std::optional<jsoncons::json> resourceContentsToJson(
    const ResourceContents &contents) {
  if (std::holds_alternative<TextResourceContents>(contents.value)) {
    return textResourceContentsToJson(
        std::get<TextResourceContents>(contents.value));
  }
  return blobResourceContentsToJson(
      std::get<BlobResourceContents>(contents.value));
}

std::optional<ResourceContents> resourceContentsFromJson(
    const jsoncons::json &value) {
  ResourceContents result;
  if (value.is_object() && value.contains("text") && !value.contains("blob")) {
    const std::optional<TextResourceContents> parsed =
        textResourceContentsFromJson(value);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.value = *parsed;
    return result;
  }
  if (value.is_object() && value.contains("blob") && !value.contains("text")) {
    const std::optional<BlobResourceContents> parsed =
        blobResourceContentsFromJson(value);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.value = *parsed;
    return result;
  }
  return std::nullopt;
}

std::optional<jsoncons::json> callToolResultToJson(
    const CallToolResult &result) {
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyResultType] = kResultTypeComplete;
  serialized["content"] = jsoncons::json::array();
  for (const ContentBlock &content : result.content) {
    const std::optional<jsoncons::json> block = contentBlockToJson(content);
    if (!block.has_value()) {
      return std::nullopt;
    }
    serialized["content"].push_back(*block);
  }
  if (result.structuredContent_jsonval.has_value()) {
    const std::optional<jsoncons::json> structured =
        jsonValToJson(*result.structuredContent_jsonval);
    if (!structured.has_value()) {
      return std::nullopt;
    }
    serialized["structuredContent"] = *structured;
  }
  if (result.isError) {
    serialized["isError"] = true;
  }
  if (!appendMeta(serialized, result.meta_jsonObj)) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<CallToolResult> callToolResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() ||
      value.get_value_or<std::string>(kKeyResultType, std::string()) !=
          kResultTypeComplete) {
    return std::nullopt;
  }
  const jsoncons::json *content = findMember(value, "content");
  if (content == nullptr || !content->is_array()) {
    return std::nullopt;
  }
  bool valid = true;
  CallToolResult result;
  for (const jsoncons::json &entry : content->array_range()) {
    const std::optional<ContentBlock> parsed = contentBlockFromJson(entry);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.content.push_back(*parsed);
  }
  if (const jsoncons::json *structured =
          findMember(value, "structuredContent")) {
    result.structuredContent_jsonval = jsonValFromJson(*structured);
  }
  if (const jsoncons::json *is_error = findMember(value, "isError")) {
    if (!is_error->is_bool()) {
      return std::nullopt;
    }
    result.isError = is_error->as<bool>();
  }
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<CallToolResult>(std::move(result))
               : std::nullopt;
}

std::optional<jsoncons::json> getPromptResultToJson(
    const GetPromptResult &result) {
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyResultType] = kResultTypeComplete;
  if (result.description.has_value()) {
    serialized["description"] = *result.description;
  }
  serialized["messages"] = jsoncons::json::array();
  for (const PromptMessage &message : result.messages) {
    const char *role = toString(message.role);
    const std::optional<jsoncons::json> content =
        contentBlockToJson(message.content);
    if (role[0] == '\0' || !content.has_value()) {
      return std::nullopt;
    }
    jsoncons::json serialized_message(jsoncons::json_object_arg);
    serialized_message["role"] = role;
    serialized_message["content"] = *content;
    serialized["messages"].push_back(std::move(serialized_message));
  }
  if (!appendMeta(serialized, result.meta_jsonObj)) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<GetPromptResult> getPromptResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() ||
      value.get_value_or<std::string>(kKeyResultType, std::string()) !=
          kResultTypeComplete) {
    return std::nullopt;
  }
  const jsoncons::json *messages = findMember(value, "messages");
  if (messages == nullptr || !messages->is_array()) {
    return std::nullopt;
  }
  bool valid = true;
  GetPromptResult result;
  result.description = parseOptionalString(value, "description", valid);
  for (const jsoncons::json &entry : messages->array_range()) {
    if (!entry.is_object()) {
      return std::nullopt;
    }
    const jsoncons::json *role = findMember(entry, "role");
    const jsoncons::json *content = findMember(entry, "content");
    if (role == nullptr || !role->is_string() || content == nullptr) {
      return std::nullopt;
    }
    const std::optional<MessageRole> parsed_role =
        roleFromString(role->as<std::string>());
    const std::optional<ContentBlock> parsed_content =
        contentBlockFromJson(*content);
    if (!parsed_role.has_value() || !parsed_content.has_value()) {
      return std::nullopt;
    }
    result.messages.push_back(PromptMessage{*parsed_role, *parsed_content});
  }
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<GetPromptResult>(std::move(result))
               : std::nullopt;
}

std::optional<jsoncons::json> readResourceResultToJson(
    const ReadResourceResult &result) {
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyResultType] = kResultTypeComplete;
  serialized["ttlMs"] = result.ttlMs;
  serialized["cacheScope"] =
      result.cacheScope == CacheScope::Public ? "public" : "private";
  serialized["contents"] = jsoncons::json::array();
  for (const ResourceContents &contents : result.contents) {
    const std::optional<jsoncons::json> item = resourceContentsToJson(contents);
    if (!item.has_value()) {
      return std::nullopt;
    }
    serialized["contents"].push_back(*item);
  }
  if (!appendMeta(serialized, result.meta_jsonObj)) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<ReadResourceResult> readResourceResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() ||
      value.get_value_or<std::string>(kKeyResultType, std::string()) !=
          kResultTypeComplete) {
    return std::nullopt;
  }
  const jsoncons::json *contents = findMember(value, "contents");
  const jsoncons::json *ttl = findMember(value, "ttlMs");
  const jsoncons::json *scope = findMember(value, "cacheScope");
  if (contents == nullptr || !contents->is_array() || ttl == nullptr ||
      !ttl->is_uint64() || scope == nullptr || !scope->is_string()) {
    return std::nullopt;
  }
  const std::string scope_value = scope->as<std::string>();
  if (scope_value != "public" && scope_value != "private") {
    return std::nullopt;
  }
  bool valid = true;
  ReadResourceResult result;
  result.ttlMs = ttl->as<std::uint64_t>();
  result.cacheScope =
      scope_value == "public" ? CacheScope::Public : CacheScope::Private;
  for (const jsoncons::json &entry : contents->array_range()) {
    const std::optional<ResourceContents> parsed =
        resourceContentsFromJson(entry);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.contents.push_back(*parsed);
  }
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<ReadResourceResult>(std::move(result))
               : std::nullopt;
}

}  // namespace CppMcp
