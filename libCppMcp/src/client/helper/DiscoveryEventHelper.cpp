// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/DiscoveryEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

bool DiscoveryEventHelper::matches(const ClientEvent &event) {
  return result(event).has_value();
}

std::optional<CppMcp::DiscoveryResult> DiscoveryEventHelper::result(
    const ClientEvent &event) {
  if (event.type != ClientEventType::Discovery) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed =
      EventExtraction::responseResult(event);
  return parsed.has_value() ? CppMcp::discoveryResultFromJson(*parsed)
                            : std::nullopt;
}

std::optional<std::string> DiscoveryEventHelper::serverName(
    const ClientEvent &event) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() && parsed->serverInfo.has_value()
             ? std::optional<std::string>(parsed->serverInfo->name)
             : std::nullopt;
}

std::optional<std::string> DiscoveryEventHelper::serverVersion(
    const ClientEvent &event) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() && parsed->serverInfo.has_value()
             ? std::optional<std::string>(parsed->serverInfo->version)
             : std::nullopt;
}

std::vector<std::string> DiscoveryEventHelper::supportedVersions(
    const ClientEvent &event) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() ? parsed->supportedVersions
                            : std::vector<std::string>();
}

std::optional<std::string> DiscoveryEventHelper::instructions(
    const ClientEvent &event) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() ? parsed->instructions : std::nullopt;
}

bool DiscoveryEventHelper::hasCapability(const ClientEvent &event,
                                         const std::string &capability) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() && parsed->capabilities.has(capability.c_str());
}

bool DiscoveryEventHelper::hasExtension(const ClientEvent &event,
                                        const std::string &extension_id) {
  const std::optional<CppMcp::DiscoveryResult> parsed = result(event);
  return parsed.has_value() && parsed->capabilities.hasExtension(extension_id);
}

}  // namespace CppMcpClient
