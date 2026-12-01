// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/ThreadPool.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/TaskManager.h"
#include "private/server/Handler/ToolsHandler.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Rpc/JsonSchemaValidator.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/Tool.h"

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <regex>
#include <set>

namespace CppMcpServer {

bool ToolsHandler::handleTasksGet(const WireRequestContext &ctx,
                                  const jsoncons::json &request,
                                  jsoncons::json &response,
                                  jsoncons::json &result) {
  if (tasksExtensionMissing(ctx, response, "tasks/get")) {
    return true;
  }
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::TasksGet)) ||
      !McpWireProtocol::requireStringParam(
          params, "taskId", response,
          CppMcp::toString(CppMcp::MethodNames::TasksGet))) {
    return true;  // Required task id is schema validation, not a task lookup
                  // miss.
  }
  const std::string task_id = params["taskId"].as<std::string>();
  auto task = task_manager_->getTask(task_id, ctx.principal);
  if (!task) {
    // Unknown/expired taskId is -32602 (Invalid params); receivers may purge
    // expired tasks and report them as not found. See SEP-2663 (Protocol
    // Errors).
    McpWireProtocol::setInvalidParams(response, "Task not found: " + task_id);
    return true;
  }
  // tasks/get returns a DetailedTask (resultType:"complete") carrying the
  // inline result/error/inputRequests; it does NOT block. Clients poll using
  // pollIntervalMs. See SEP-2663 (Retrieving Tasks).
  result = task_manager_->detailedTaskToJson(task);
  return true;
}

bool ToolsHandler::handleTasksUpdate(const WireRequestContext &ctx,
                                     const jsoncons::json &request,
                                     jsoncons::json &response,
                                     jsoncons::json &result) {
  if (tasksExtensionMissing(ctx, response, "tasks/update")) {
    return true;
  }
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::TasksUpdate)) ||
      !McpWireProtocol::requireStringParam(
          params, "taskId", response,
          CppMcp::toString(CppMcp::MethodNames::TasksUpdate))) {
    return true;
  }
  // SEP-2663 requires inputResponses on every tasks/update request.
  if (!params.contains(CppMcp::kKeyInputResponses) ||
      !params[CppMcp::kKeyInputResponses].is_object()) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: tasks/update requires object inputResponses");
    return true;
  }
  const std::string task_id = params["taskId"].as<std::string>();
  auto task = task_manager_->getTask(task_id, ctx.principal);
  if (!task) {
    McpWireProtocol::setInvalidParams(response, "Task not found: " + task_id);
    return true;
  }

  // Snapshot what the resume worker needs. The task manager accepts only
  // currently outstanding keys, ignores unknown/already-satisfied keys, and
  // accumulates partial updates until every outstanding request has a response.
  std::string tool_name;
  jsoncons::json arguments;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (task->status != "input_required") {
      McpWireProtocol::setInvalidParams(
          response, "Task is not awaiting input: " + task_id);
      return true;
    }
    tool_name = task->toolName;
    arguments = task->arguments;
  }

  const std::shared_ptr<const ToolDefinition> definition =
      findToolDefinition(tool_name);
  if (!definition || !definition->tool) {
    // The tool was unregistered while the task was paused; fail the task so the
    // client's tasks/get returns a terminal error rather than hanging.
    jsoncons::json error(jsoncons::json_object_arg);
    error[CppMcp::kKeyCode] =
        CppMcp::toInt(CppMcp::JsonRpcErrorCode::InternalError);
    error[CppMcp::kKeyMessage] = "Tool unavailable: " + tool_name;
    task_manager_->failTask(task_id, error);
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Tool unavailable: " + tool_name);
    return true;
  }

  TaskManager::InputUpdate update = task_manager_->submitInputResponses(
      task, params[CppMcp::kKeyInputResponses]);
  if (!update.task_was_waiting) {
    McpWireProtocol::setInvalidParams(response,
                                      "Task is not awaiting input: " + task_id);
    return true;
  }
  if (update.invalid_response) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: task inputResponses contains a malformed "
        "response for an outstanding request");
    return true;
  }

  if (!update.ready_to_resume) {
    result = jsoncons::json::object();
    return true;
  }

  // Resume by re-running the tool on a fresh worker with the supplied inputs;
  // task continuation state remains server-owned and is never echoed by the
  // client.
  CppMcp::InputContext input_context;
  input_context.principal = ctx.principal;
  CppMcp::RequestId request_id;
  request_id.value = task_id;
  input_context.requestId = std::move(request_id);
  for (const auto &entry : update.input_responses) {
    input_context.inputResponses_jsonObj.emplace(
        entry.first, CppMcp::jsonObjFromJson(entry.second));
  }
  input_context.requestState = std::move(update.request_state);
  input_context.clientCapabilities = ctx.client_capabilities;
  const std::string arguments_jsonObj = CppMcp::jsonObjFromJson(arguments);
  if (!task_pool_.submit(
          std::bind(&ToolsHandler::runToolTaskWorker, this, task_id, definition,
                    std::move(input_context), arguments_jsonObj))) {
    jsoncons::json error(jsoncons::json_object_arg);
    error[CppMcp::kKeyCode] =
        CppMcp::toInt(CppMcp::JsonRpcErrorCode::InternalError);
    error[CppMcp::kKeyMessage] =
        "Task worker pool stopped before the task could resume";
    task_manager_->failTask(task_id, error);
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              error[CppMcp::kKeyMessage].as<std::string>());
    return true;
  }

  // tasks/update returns an empty ack (resultType:"complete"); the task remains
  // observable through tasks/get and notifications/tasks. See SEP-2663.
  result = jsoncons::json::object();
  return true;
}

bool ToolsHandler::handleTasksCancel(const WireRequestContext &ctx,
                                     const jsoncons::json &request,
                                     jsoncons::json &response,
                                     jsoncons::json &result) {
  if (tasksExtensionMissing(ctx, response, "tasks/cancel")) {
    return true;
  }
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::TasksCancel)) ||
      !McpWireProtocol::requireStringParam(
          params, "taskId", response,
          CppMcp::toString(CppMcp::MethodNames::TasksCancel))) {
    return true;  // Validate cancel target before delegating to task manager.
  }
  const std::string task_id = params["taskId"].as<std::string>();
  jsoncons::json error(jsoncons::json_object_arg);
  // cancelTask rejects unknown task ids, acknowledges known terminal tasks as
  // idempotent no-ops, and otherwise transitions the task to "cancelled".
  // See SEP-2663 (Task Cancellation). tasks/cancel returns an empty ack.
  if (!task_manager_->cancelTask(task_id, error, ctx.principal)) {
    response[CppMcp::kKeyError] = error;
  } else {
    result = jsoncons::json::object();
  }
  return true;
}

bool ToolsHandler::serializeToolResult(
    const CppMcp::CallToolResult &tool_result, jsoncons::json &serialized) {
  const std::optional<jsoncons::json> converted =
      CppMcp::callToolResultToJson(tool_result);
  if (!converted.has_value()) {
    return false;
  }
  serialized = *converted;
  return true;
}

void ToolsHandler::sendTaskStatus(
    const std::shared_ptr<TaskManager::TaskState> &task) {
  if (!task) {
    return;
  }
  std::string task_id;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    task_id = task->taskId;
  }
  // SEP-2663: task state changes are delivered as `notifications/tasks`
  // carrying the full DetailedTask to subscribers of this task id (via
  // subscriptions/listen).
  std::string owner;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    owner = task->owner;
  }
  jsoncons::json notification = task_manager_->detailedTaskToJson(task);
  notification.erase(CppMcp::kKeyResultType);
  getServer().notifyTaskUpdated(task_id, owner,
                                CppMcp::jsonObjFromJson(notification));
}

void ToolsHandler::createToolTask(
    const WireRequestContext &ctx, const jsoncons::json &arguments,
    const std::shared_ptr<const ToolDefinition> &definition,
    jsoncons::json &response, jsoncons::json &result) {
  const std::shared_ptr<Tool> &tool = definition->tool;
  auto task = task_manager_->createToolTask(ctx.principal, tool->getName(),
                                            /*ttl_ms=*/jsoncons::json(nullptr));
  if (!task) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::ServerError,
                              "Task capacity reached for this client");
    return;
  }
  // Retain the original arguments so an `input_required` task can be resumed by
  // re-running the tool after `tasks/update` (MRTR tasks workflow).
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    task->arguments = arguments;
  }
  // A task-augmented tools/call returns a CreateTaskResult (resultType:"task")
  // carrying the task data; the real CallToolResult is fetched later via
  // tasks/get. See SEP-2663 (Creating Tasks).
  result = task_manager_->taskToJson(task);
  result[CppMcp::kKeyResultType] = CppMcp::kResultTypeTask;

  std::string task_id;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    task_id = task->taskId;
  }
  task_manager_->setCancelCallback(task_id, [tool, task_id]() {
    CppMcp::RequestId request_id;
    request_id.value = task_id;
    return tool->cancel(std::string(), request_id);
  });

  CppMcp::InputContext input_context;
  input_context.principal = ctx.principal;
  CppMcp::RequestId request_id;
  request_id.value = task_id;
  input_context.requestId = std::move(request_id);
  input_context.clientCapabilities = ctx.client_capabilities;
  const std::string arguments_jsonObj = CppMcp::jsonObjFromJson(arguments);
  if (!task_pool_.submit(
          std::bind(&ToolsHandler::runToolTaskWorker, this, task_id, definition,
                    std::move(input_context), arguments_jsonObj))) {
    jsoncons::json error(jsoncons::json_object_arg);
    error[CppMcp::kKeyCode] =
        CppMcp::toInt(CppMcp::JsonRpcErrorCode::InternalError);
    error[CppMcp::kKeyMessage] =
        "Task worker pool stopped before the task could start";
    task_manager_->failTask(task_id, error);
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              error[CppMcp::kKeyMessage].as<std::string>());
    result = jsoncons::json::object();
  }
}

void ToolsHandler::runToolTaskWorker(
    const std::string &task_id,
    const std::shared_ptr<const ToolDefinition> &definition,
    const CppMcp::InputContext &context, const std::string &arguments_jsonObj) {
  try {
    const std::shared_ptr<Tool> &tool = definition->tool;
    const auto tool_result = tool->execute(context, arguments_jsonObj);

    if (std::holds_alternative<CppMcp::InputRequiredResult>(tool_result)) {
      const std::optional<jsoncons::json> converted =
          CppMcp::inputRequiredResultToJson(
              std::get<CppMcp::InputRequiredResult>(tool_result),
              context.clientCapabilities);
      if (converted.has_value()) {
        const jsoncons::json input_requests =
            converted->contains(CppMcp::kKeyInputRequests)
                ? converted->at(CppMcp::kKeyInputRequests)
                : jsoncons::json(nullptr);
        const jsoncons::json request_state =
            converted->contains(CppMcp::kKeyRequestState)
                ? converted->at(CppMcp::kKeyRequestState)
                : jsoncons::json(nullptr);
        if (!task_manager_->setInputRequired(task_id, input_requests,
                                             request_state)) {
          jsoncons::json error(jsoncons::json_object_arg);
          error[CppMcp::kKeyCode] =
              static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
          error[CppMcp::kKeyMessage] =
              "Task reused or emitted invalid input request keys";
          task_manager_->failTask(task_id, error);
        }
        return;
      }
      // Nothing the client can fulfill remained: fail rather than loop.
      jsoncons::json error(jsoncons::json_object_arg);
      error[CppMcp::kKeyCode] =
          static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
      error[CppMcp::kKeyMessage] =
          "Task requested input the client cannot fulfill";
      task_manager_->failTask(task_id, error);
      return;
    }

    jsoncons::json shaped;
    if (!serializeToolResult(std::get<CppMcp::CallToolResult>(tool_result),
                             shaped)) {
      jsoncons::json error(jsoncons::json_object_arg);
      error[CppMcp::kKeyCode] =
          static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
      error[CppMcp::kKeyMessage] = "Tool returned an invalid CallToolResult";
      task_manager_->failTask(task_id, error);
      return;
    }
    const jsoncons::json &out_schema = definition->outputSchema;
    const bool tool_reported_error =
        shaped.is_object() && shaped.get_value_or<bool>("isError", false);
    if (!tool_reported_error && !out_schema.is_null() && shaped.is_object()) {
      std::string output_error;
      const bool missing = !shaped.contains("structuredContent");
      if (missing ||
          !validateJsonAgainstBasicSchema(shaped["structuredContent"],
                                          out_schema, output_error)) {
        jsoncons::json error(jsoncons::json_object_arg);
        error[CppMcp::kKeyCode] =
            static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
        error[CppMcp::kKeyMessage] =
            missing ? "Tool declared an outputSchema but returned no "
                      "structuredContent"
                    : "Tool returned structuredContent that does not "
                      "match outputSchema: " +
                          output_error;
        task_manager_->failTask(task_id, error);
        return;
      }
    }
    // SEP-2663: both successful and isError:true tool results are COMPLETED
    // tasks; the CallToolResult (including isError) is carried in `result`. The
    // `failed` status is reserved for thrown exceptions / protocol errors
    // handled in the catch blocks below. See server/tools.md (Tool Execution
    // Errors) and the tasks extension.
    task_manager_->completeTask(task_id, shaped);
  } catch (const std::exception &) {
    jsoncons::json error(jsoncons::json_object_arg);
    error[CppMcp::kKeyCode] =
        static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
    error[CppMcp::kKeyMessage] = "Task execution failed";
    task_manager_->failTask(task_id, error);
  } catch (...) {
    jsoncons::json error(jsoncons::json_object_arg);
    error[CppMcp::kKeyCode] =
        static_cast<int>(CppMcp::JsonRpcErrorCode::InternalError);
    error[CppMcp::kKeyMessage] = "Task execution failed";
    task_manager_->failTask(task_id, error);
  }
}

}  // namespace CppMcpServer
