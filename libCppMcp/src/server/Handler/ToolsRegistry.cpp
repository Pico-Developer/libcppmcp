// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPHttpHeaders.h"
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/ToolsHandler.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Rpc/ToolSchema.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/Tool.h"

#include <optional>
#include <utility>

namespace CppMcpServer {

// Forwards a ToolDefinition's server binding to its wrapped Tool so the shared
// Registry<const ToolDefinition> can bind on add and unbind on remove. Defined
// here where Tool is a complete type.
bool ToolDefinition::bindServer(MCPServer *server) const {
  return tool && tool->bindServer(server);
}

// ToolsHandler: Registry APIs
// ============================================================================

bool ToolsHandler::registerTool(const std::shared_ptr<Tool> &tool) {
  if (!tool) {
    return false;
  }
  // Tool names SHOULD be 1-128 chars using only [A-Za-z0-9_.-] and SHOULD be
  // unique within a server -- server/tools.md (Tool Names). Reject malformed
  // names here, mirroring the schema-validation rejection above.
  if (!CppMcpServer::isValidToolName(tool->getName())) {
    return false;
  }

  auto definition = std::make_shared<ToolDefinition>();
  definition->tool = tool;
  definition->inputSchema = effectiveToolInputSchema(
      parseToolInputSchema(tool->getInputSchemaJsonObj()));
  definition->outputSchema =
      parseToolOutputSchema(tool->getOutputSchemaJsonObj());
  definition->annotations = toolAnnotationsToJson(tool->getAnnotations());
  definition->headerSpecs =
      CppMcp::collectMcpHeaderParamSpecs(definition->inputSchema);
  definition->taskSupport = tool->getTaskSupport();

  // addIfAbsent performs the Tool-name uniqueness check and the server bind
  // atomically under the registry lock, returning null on a name conflict (in
  // which case the definition is left unbound).
  const std::string name = tool->getName();
  if (!registry_.addIfAbsent(
          std::move(definition), [&name](const ToolDefinition &existing) {
            return existing.tool && existing.tool->getName() == name;
          })) {
    return false;
  }

  if (tool->getRateLimitRule().has_value()) {
    getServer().rateLimiter().setObjectRule(
        CppMcp::toString(CppMcp::MethodNames::ToolsCall), tool->getName(),
        *tool->getRateLimitRule());
  }

  // Notify connected clients that the tools list changed.
  broadcastListChanged();
  return true;
}

bool ToolsHandler::unregisterTool(const std::shared_ptr<Tool> &tool) {
  if (!tool) {
    return false;
  }
  // Callers hold the Tool, not the ToolDefinition, so remove by wrapped-Tool
  // identity. removeIf unbinds the definition (and thus the Tool).
  const std::shared_ptr<const ToolDefinition> removed = registry_.removeIf(
      [&tool](const std::shared_ptr<const ToolDefinition> &definition) {
        return definition && definition->tool == tool;
      });
  return onToolRemoved(removed);
}

bool ToolsHandler::onToolRemoved(
    const std::shared_ptr<const ToolDefinition> &removed) {
  if (!removed || !removed->tool) {
    return false;
  }
  getServer().rateLimiter().removeObjectRule(
      CppMcp::toString(CppMcp::MethodNames::ToolsCall),
      removed->tool->getName());
  broadcastListChanged();
  return true;
}

std::vector<std::shared_ptr<Tool>> ToolsHandler::snapshotTools() const {
  std::vector<std::shared_ptr<Tool>> tools;
  for (const auto &definition : snapshotToolDefinitions()) {
    if (definition && definition->tool) {
      tools.push_back(definition->tool);
    }
  }
  return tools;
}

std::vector<CppMcp::McpHeaderParamSpec> ToolsHandler::toolHeaderSpecs(
    const std::string &tool_name) const {
  const std::shared_ptr<const ToolDefinition> definition =
      findToolDefinition(tool_name);
  return definition ? definition->headerSpecs
                    : std::vector<CppMcp::McpHeaderParamSpec>();
}

bool ToolsHandler::hasTaskCapableTools() const {
  for (const auto &definition : snapshotToolDefinitions()) {
    if (!definition) {
      continue;
    }
    const std::optional<CppMcp::TaskSupport> task_support =
        definition->taskSupport;
    if (task_support == CppMcp::TaskSupport::Optional ||
        task_support == CppMcp::TaskSupport::Required) {
      return true;
    }
  }
  return false;
}

bool ToolsHandler::hasTools() const { return !registry_.empty(); }

std::vector<std::shared_ptr<const ToolDefinition>>
ToolsHandler::snapshotToolDefinitions() const {
  return registry_.snapshot();
}

std::shared_ptr<const ToolDefinition> ToolsHandler::findToolDefinition(
    const std::string &name) const {
  return registry_.findIf([&name](const ToolDefinition &definition) {
    return definition.tool && definition.tool->getName() == name;
  });
}

void ToolsHandler::broadcastListChanged() {
  WireMethodHandler::broadcastListChanged(
      CppMcp::kCapabilityTools,
      CppMcp::MethodNames::NotificationsToolsListChanged);
}

// ToolsHandler: In-flight tracking + cancellation
// ============================================================================

void ToolsHandler::trackToolCallStart(const jsoncons::json &request_id,
                                      const std::shared_ptr<Tool> &tool) {
  const std::string id_str = CppMcp::jsonRpcIdToKey(request_id);
  if (id_str.empty() || !tool) {
    return;
  }
  std::lock_guard<std::mutex> lock(inflight_mutex_);
  active_tool_calls_[id_str] = ActiveToolCall{tool, request_id};
}

void ToolsHandler::trackToolCallEnd(const jsoncons::json &request_id) {
  const std::string id_str = CppMcp::jsonRpcIdToKey(request_id);
  if (id_str.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(inflight_mutex_);
  active_tool_calls_.erase(id_str);
}

bool ToolsHandler::onNotificationCancelCall(const jsoncons::json &request_id) {
  const std::string id_str = CppMcp::jsonRpcIdToKey(request_id);
  if (id_str.empty()) {
    return false;
  }

  std::shared_ptr<Tool> tool;
  {
    std::lock_guard<std::mutex> lock(inflight_mutex_);
    auto it = active_tool_calls_.find(id_str);
    if (it != active_tool_calls_.end()) {
      tool = it->second.tool;
    }
  }
  // Route a client notifications/cancelled to the specific in-flight tool
  // tracked for this request id so the running synchronous call can
  // cooperatively cancel. Task-augmented calls are cancelled separately via
  // tasks/cancel. The cancelled request id is the response stream key.
  if (tool) {
    const std::optional<CppMcp::RequestId> typed_request_id =
        CppMcp::requestIdFromJson(request_id);
    return typed_request_id.has_value() &&
           tool->cancel(id_str, *typed_request_id);
  }
  return false;
}

void ToolsHandler::onStreamClosed(const std::string &stream_key) {
  std::shared_ptr<Tool> tool;
  jsoncons::json request_id = nullptr;
  {
    std::lock_guard<std::mutex> lock(inflight_mutex_);
    auto it = active_tool_calls_.find(stream_key);
    if (it != active_tool_calls_.end()) {
      tool = it->second.tool;
      request_id = it->second.request_id;
    }
  }
  if (tool) {
    const std::optional<CppMcp::RequestId> typed_request_id =
        CppMcp::requestIdFromJson(request_id);
    if (typed_request_id.has_value()) {
      (void)tool->cancel(stream_key, *typed_request_id);
    }
  }
}

}  // namespace CppMcpServer
