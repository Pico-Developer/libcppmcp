// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"

#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for successful `server/discover` events.
 */
namespace DiscoveryEventHelper {
/**
 * @brief Reports whether the event is a successful discovery response.
 * @param event Event to inspect.
 * @return True when discovery has a JSON-RPC result object.
 */
bool matches(const ClientEvent &event);

/**
 * @brief Parses the complete typed discovery result.
 * @param event Discovery event.
 * @return Owned discovery result, or nullopt when the event is malformed.
 */
std::optional<CppMcp::DiscoveryResult> result(const ClientEvent &event);

/**
 * @brief Extracts the server implementation name.
 * @param event Discovery event.
 * @return Name, or nullopt.
 */
std::optional<std::string> serverName(const ClientEvent &event);

/**
 * @brief Extracts the server implementation version.
 * @param event Discovery event.
 * @return Version, or nullopt.
 */
std::optional<std::string> serverVersion(const ClientEvent &event);

/**
 * @brief Extracts supported MCP protocol versions.
 * @param event Discovery event.
 * @return Protocol versions in wire order, or empty when the result is
 * malformed.
 */
std::vector<std::string> supportedVersions(const ClientEvent &event);

/**
 * @brief Extracts optional server instructions.
 * @param event Discovery event.
 * @return Instructions, or nullopt.
 */
std::optional<std::string> instructions(const ClientEvent &event);

/**
 * @brief Tests whether a top-level server capability object is present.
 * @param event Discovery event.
 * @param capability Capability name such as `tools` or `resources`.
 * @return True when the named capability is an object.
 */
bool hasCapability(const ClientEvent &event, const std::string &capability);

/**
 * @brief Tests whether the server declared an MCP extension.
 * @param event Discovery event.
 * @param extension_id Extension identifier.
 * @return True when `capabilities.extensions[extension_id]` is an object.
 */
bool hasExtension(const ClientEvent &event, const std::string &extension_id);
}  // namespace DiscoveryEventHelper

}  // namespace CppMcpClient
