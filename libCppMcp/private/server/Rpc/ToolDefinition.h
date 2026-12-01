// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPHttpHeaders.h"
#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <memory>
#include <optional>
#include <vector>

namespace CppMcpServer {

class Tool;
class MCPServer;

/**
 * @brief Immutable private wire/runtime definition for one registered Tool.
 *
 * Neutral public schema and annotation models are converted once when the Tool
 * is registered. List, call, Task, and HTTP routing paths share this snapshot.
 */
struct ToolDefinition {
  std::shared_ptr<Tool> tool;
  jsoncons::json inputSchema = jsoncons::json::object();
  jsoncons::json outputSchema = jsoncons::json(nullptr);
  jsoncons::json annotations = jsoncons::json::object();
  std::vector<CppMcp::McpHeaderParamSpec> headerSpecs;
  std::optional<CppMcp::TaskSupport> taskSupport;

  // Forwards the server binding to the wrapped Tool so this definition can be
  // stored in the shared Registry<const ToolDefinition> (which binds on add and
  // unbinds on remove). Const because it only mutates the Tool, not the
  // definition snapshot. Defined in ToolsRegistry.cpp where Tool is complete.
  bool bindServer(MCPServer *server) const;
};

}  // namespace CppMcpServer
