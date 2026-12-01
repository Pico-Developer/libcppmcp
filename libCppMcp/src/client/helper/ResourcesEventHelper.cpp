// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/ResourcesEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

std::optional<CppMcp::ListResourcesResult> ResourcesEventHelper::listResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::ResourcesList))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::listResourcesResultFromJson(*result)
                            : std::nullopt;
}

std::vector<std::string> ResourcesEventHelper::uris(const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ListResourcesResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  values.reserve(parsed->resources.size());
  for (const CppMcp::ResourceDefinition &resource : parsed->resources) {
    values.push_back(resource.uri);
  }
  return values;
}

std::vector<std::string> ResourcesEventHelper::names(const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ListResourcesResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  values.reserve(parsed->resources.size());
  for (const CppMcp::ResourceDefinition &resource : parsed->resources) {
    values.push_back(resource.name);
  }
  return values;
}

std::optional<CppMcp::ResourceDefinition> ResourcesEventHelper::findByUri(
    const ClientEvent &event, const std::string &uri) {
  const std::optional<CppMcp::ListResourcesResult> parsed = listResult(event);
  if (!parsed.has_value()) {
    return std::nullopt;
  }
  for (const CppMcp::ResourceDefinition &resource : parsed->resources) {
    if (resource.uri == uri) {
      return resource;
    }
  }
  return std::nullopt;
}

std::optional<CppMcp::ListResourceTemplatesResult>
ResourcesEventHelper::templateListResult(const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event,
          CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value()
             ? CppMcp::listResourceTemplatesResultFromJson(*result)
             : std::nullopt;
}

std::vector<std::string> ResourcesEventHelper::uriTemplates(
    const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ListResourceTemplatesResult> parsed =
      templateListResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  values.reserve(parsed->resourceTemplates.size());
  for (const CppMcp::ResourceTemplateDefinition &resource_template :
       parsed->resourceTemplates) {
    values.push_back(resource_template.uriTemplate);
  }
  return values;
}

std::optional<CppMcp::ReadResourceResult> ResourcesEventHelper::readResult(
    const ClientEvent &event) {
  if (!EventExtraction::successfulMethod(
          event, CppMcp::toString(CppMcp::MethodNames::ResourcesRead))) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> result =
      EventExtraction::responseResult(event);
  return result.has_value() ? CppMcp::readResourceResultFromJson(*result)
                            : std::nullopt;
}

std::vector<std::string> ResourcesEventHelper::textContents(
    const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ReadResourceResult> parsed = readResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  for (const CppMcp::ResourceContents &contents : parsed->contents) {
    if (std::holds_alternative<CppMcp::TextResourceContents>(contents.value)) {
      values.push_back(
          std::get<CppMcp::TextResourceContents>(contents.value).text);
    }
  }
  return values;
}

std::vector<std::string> ResourcesEventHelper::blobContents(
    const ClientEvent &event) {
  std::vector<std::string> values;
  const std::optional<CppMcp::ReadResourceResult> parsed = readResult(event);
  if (!parsed.has_value()) {
    return values;
  }
  for (const CppMcp::ResourceContents &contents : parsed->contents) {
    if (std::holds_alternative<CppMcp::BlobResourceContents>(contents.value)) {
      values.push_back(
          std::get<CppMcp::BlobResourceContents>(contents.value).blob);
    }
  }
  return values;
}

}  // namespace CppMcpClient
