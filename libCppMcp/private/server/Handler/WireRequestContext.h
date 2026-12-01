// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Private parsed-wire request context used by built-in handlers.
 */
struct WireRequestContext {
  std::string method;
  jsoncons::json id = jsoncons::json::null();
  jsoncons::json progress_token = jsoncons::json::null();
  std::string protocol_version;
  jsoncons::json client_info = jsoncons::json::null();
  CppMcp::ClientCapabilities client_capabilities;
  std::optional<std::string> log_level;
  std::map<std::string, std::string> additional_meta_jsonval;
  std::string principal;
  std::vector<std::string> granted_scopes;

  bool hasScope(const std::string &scope) const;
  bool hasExtension(const std::string &id) const;
  bool hasCapability(const char *key) const;
  bool clientSupportsRoots() const;
  bool clientSupportsSampling() const;
  bool clientSupportsSamplingTools() const;
  bool clientSupportsElicitation() const;
  bool clientSupportsTasks() const;
};

}  // namespace CppMcpServer
