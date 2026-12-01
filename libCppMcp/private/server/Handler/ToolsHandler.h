// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/ThreadPool.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/TaskManager.h"
#include "private/server/Handler/WireMethodHandler.h"
#include "private/server/Rpc/ToolDefinition.h"

#include "common/MRTR.h"

#include <jsoncons/json.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

class Tool;
class TaskManager;

/**
 * @brief Handler for MCP tool methods.
 *
 * Implements:
 * - `tools/list`
 * - `tools/call`
 * - `tasks/get`
 * - `tasks/update`
 * - `tasks/cancel`
 *
 * Tracks synchronous in-flight tool calls by request id so client
 * `notifications/cancelled` can be routed to the correct tool instance.
 * Task-augmented calls are run on handler-owned worker threads and are
 * cancelled through `tasks/cancel` using TaskManager callbacks.
 *
 * This handler is private to the library, so its task manager, registry, and
 * worker state are stored directly.
 */
class ToolsHandler final : public WireMethodHandler {
 public:
  /** @brief Creates the Tool and Task method handler. */
  ToolsHandler();

  /**
   * @brief Joins task worker threads and releases registered tool references.
   */
  ~ToolsHandler() override;

  /** @brief Stops accepting task work and joins all task workers. */
  void shutdown();

  /** @brief Reports whether the caller is one of this handler's task workers.
   */
  bool ownsCurrentTaskWorker() const;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

  /**
   * @brief Registers an MCP Tool capability and advertises it through
   * `tools/list`.
   * @param tool Tool implementation; null pointers are ignored by the
   * implementation.
   * @throws std::bad_alloc if updating the registry fails.
   */
  bool registerTool(const std::shared_ptr<Tool> &tool);

  /**
   * @brief Removes a specific tool instance from the registry.
   * @param tool Tool pointer to remove.
   * @return True if the instance was registered and removed.
   */
  bool unregisterTool(const std::shared_ptr<Tool> &tool);

  /**
   * @brief Copies registered tools for lock-free `tools/list` iteration.
   * @return Snapshot of registered tool implementations.
   */
  std::vector<std::shared_ptr<Tool>> snapshotTools() const;

  /**
   * @brief Returns cached SEP-2243 header parameter definitions for one Tool.
   * @param tool_name Registered Tool name.
   * @return Immutable copied header specs, or an empty vector when absent.
   */
  std::vector<CppMcp::McpHeaderParamSpec> toolHeaderSpecs(
      const std::string &tool_name) const;

  /**
   * @brief Reports whether the server should advertise the MCP `tools`
   * capability.
   * @return True when at least one tool is registered.
   */
  bool hasTools() const;

  /**
   * @brief Reports whether any registered tool supports task execution.
   * @return True when at least one tool has task support (optional/required).
   */
  bool hasTaskCapableTools() const;

  /**
   * @brief Attempts cooperative cancellation for an in-flight synchronous
   * `tools/call`.
   * @param request_id Original JSON-RPC request id.
   * @return True if a tracked tool accepted the cancellation request.
   */
  bool onNotificationCancelCall(const jsoncons::json &request_id) override;
  void onStreamClosed(const std::string &stream_key) override;

 private:
  static bool hasObjectType(const jsoncons::json &schema);
  static jsoncons::json normalizeObjectSchema(jsoncons::json schema,
                                              bool closed_empty = false);
  static bool isEmptyObjectSchema(const jsoncons::json &schema);
  static jsoncons::json effectiveToolInputSchema(const jsoncons::json &schema);
  static bool validateJsonAgainstBasicSchema(const jsoncons::json &value,
                                             const jsoncons::json &schema,
                                             std::string &error);
  static bool tasksExtensionMissing(const WireRequestContext &ctx,
                                    jsoncons::json &response,
                                    const char *method);
  static jsoncons::json makeToolExecution(
      const std::optional<CppMcp::TaskSupport> &task_support);

  static bool serializeToolResult(const CppMcp::CallToolResult &tool_result,
                                  jsoncons::json &serialized);
  std::vector<std::shared_ptr<const ToolDefinition>> snapshotToolDefinitions()
      const;
  std::shared_ptr<const ToolDefinition> findToolDefinition(
      const std::string &name) const;
  bool handleToolsList(const WireRequestContext &ctx,
                       const jsoncons::json &request, jsoncons::json &response,
                       jsoncons::json &result);
  bool handleToolsCall(const WireRequestContext &ctx,
                       const jsoncons::json &request, jsoncons::json &response,
                       jsoncons::json &result);
  bool handleTasksGet(const WireRequestContext &ctx,
                      const jsoncons::json &request, jsoncons::json &response,
                      jsoncons::json &result);
  bool handleTasksUpdate(const WireRequestContext &ctx,
                         const jsoncons::json &request,
                         jsoncons::json &response, jsoncons::json &result);
  bool handleTasksCancel(const WireRequestContext &ctx,
                         const jsoncons::json &request,
                         jsoncons::json &response, jsoncons::json &result);
  void createToolTask(const WireRequestContext &ctx,
                      const jsoncons::json &arguments,
                      const std::shared_ptr<const ToolDefinition> &definition,
                      jsoncons::json &response, jsoncons::json &result);
  void executeToolSync(
      const WireRequestContext &ctx,
      const std::shared_ptr<const ToolDefinition> &definition,
      const jsoncons::json &arguments,
      const std::map<std::string, jsoncons::json> &input_responses,
      std::optional<std::string> request_state, jsoncons::json &response,
      jsoncons::json &result);
  void runToolTaskWorker(
      const std::string &task_id,
      const std::shared_ptr<const ToolDefinition> &definition,
      const CppMcp::InputContext &context,
      const std::string &arguments_jsonObj);
  void trackToolCallStart(const jsoncons::json &request_id,
                          const std::shared_ptr<Tool> &tool);
  void trackToolCallEnd(const jsoncons::json &request_id);
  void sendTaskStatus(const std::shared_ptr<TaskManager::TaskState> &task);
  bool onToolRemoved(const std::shared_ptr<const ToolDefinition> &removed);
  void broadcastListChanged();

  std::shared_ptr<TaskManager> task_manager_;
  Registry<const ToolDefinition> registry_;
  CppMcp::ThreadPool task_pool_;
  struct ActiveToolCall {
    std::shared_ptr<Tool> tool;
    jsoncons::json request_id = nullptr;
  };

  mutable std::mutex inflight_mutex_;
  std::map<std::string, ActiveToolCall> active_tool_calls_;
};

}  // namespace CppMcpServer
