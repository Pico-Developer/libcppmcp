// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/ToolsHandler.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/ThreadPool.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/TaskManager.h"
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

// Fixed worker count for the task-execution pool.
static constexpr std::size_t kTaskWorkerThreads = 16;

// ToolsHandler: Local helpers
// ============================================================================

bool ToolsHandler::hasObjectType(const jsoncons::json &schema) {
  return schema.is_object() && schema.contains("type") &&
         schema["type"].is_string() && schema["type"] == "object";
}

jsoncons::json ToolsHandler::normalizeObjectSchema(jsoncons::json schema,
                                                   bool closed_empty) {
  if (!schema.is_object()) {
    schema = jsoncons::json::object();
  }
  if (schema.empty() && !hasObjectType(schema)) {
    schema["type"] = "object";
  }
  if (closed_empty && !schema.contains("properties") &&
      !schema.contains("additionalProperties")) {
    schema["additionalProperties"] = false;
  }
  return schema;
}

bool ToolsHandler::isEmptyObjectSchema(const jsoncons::json &schema) {
  return schema.is_object() && schema.empty();
}

jsoncons::json ToolsHandler::effectiveToolInputSchema(
    const jsoncons::json &schema) {
  // For tools with no parameters MCP recommends the closed empty-object schema
  // `{ "type": "object", "additionalProperties": false }`; normalize an empty
  // schema to that so listings advertise a valid inputSchema. See
  // server/tools.md (Tool with no parameters).
  return isEmptyObjectSchema(schema) ? normalizeObjectSchema(schema, true)
                                     : schema;
}

bool ToolsHandler::validateJsonAgainstBasicSchema(const jsoncons::json &value,
                                                  const jsoncons::json &schema,
                                                  std::string &error) {
  const auto result = JsonSchemaValidator::validate(value, schema);
  if (!result.ok) {
    error = result.error;
  }
  return result.ok;
}

// SEP-2663: every task method requires the client to have declared the tasks
// extension. Returns true (and fills `response` with a
// MissingRequiredClientCapability error) when the gate blocks the request;
// `method` names the guarded method for the error message.
bool ToolsHandler::tasksExtensionMissing(const WireRequestContext &ctx,
                                         jsoncons::json &response,
                                         const char *method) {
  if (ctx.clientSupportsTasks()) {
    return false;
  }
  jsoncons::json required(jsoncons::json_object_arg);
  required["extensions"][CppMcp::kExtensionTasks] = jsoncons::json::object();
  McpWireProtocol::setMissingRequiredClientCapability(
      response,
      std::string(
          "Client does not support the tasks extension, required for ") +
          method,
      std::move(required));
  return true;
}

// Builds the MCP `execution` object from a tool's typed task-support setting,
// or an empty object when the tool did not opt into tasks.
jsoncons::json ToolsHandler::makeToolExecution(
    const std::optional<CppMcp::TaskSupport> &task_support) {
  jsoncons::json out(jsoncons::json_object_arg);
  if (task_support.has_value()) {
    out["taskSupport"] = CppMcp::toString(*task_support);
  }
  return out;
}

// ToolsHandler: Lifecycle
// ============================================================================

ToolsHandler::ToolsHandler()
    : WireMethodHandler({CppMcp::toString(CppMcp::MethodNames::ToolsList),
                         CppMcp::toString(CppMcp::MethodNames::ToolsCall),
                         CppMcp::toString(CppMcp::MethodNames::TasksGet),
                         CppMcp::toString(CppMcp::MethodNames::TasksUpdate),
                         CppMcp::toString(CppMcp::MethodNames::TasksCancel)}),
      task_manager_(std::make_shared<TaskManager>()),
      registry_(this),
      task_pool_(kTaskWorkerThreads) {
  task_manager_->setStatusNotifier(
      std::bind(&ToolsHandler::sendTaskStatus, this, std::placeholders::_1));
}

ToolsHandler::~ToolsHandler() {
  // Join task workers first; the Registry destructor unbinds every remaining
  // ToolDefinition (and thus its Tool) from the server.
  shutdown();
}

void ToolsHandler::shutdown() { task_pool_.join(); }

bool ToolsHandler::ownsCurrentTaskWorker() const {
  return task_pool_.ownsCurrentThread();
}

bool ToolsHandler::handle(const WireRequestContext &ctx,
                          const jsoncons::json &request,
                          jsoncons::json &response, jsoncons::json &result) {
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::ToolsList)) {
    return handleToolsList(ctx, request, response, result);
  }
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::ToolsCall)) {
    return handleToolsCall(ctx, request, response, result);
  }
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::TasksGet)) {
    return handleTasksGet(ctx, request, response, result);
  }
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::TasksUpdate)) {
    return handleTasksUpdate(ctx, request, response, result);
  }
  return handleTasksCancel(ctx, request, response, result);
}

// ToolsHandler: JSON-RPC dispatch
// ============================================================================

bool ToolsHandler::handleToolsList(const WireRequestContext &ctx,
                                   const jsoncons::json &request,
                                   jsoncons::json &response,
                                   jsoncons::json &result) {
  const jsoncons::json params = McpWireProtocol::optionalObjectParams(
      request, response, CppMcp::toString(CppMcp::MethodNames::ToolsList));
  if (params.is_null()) {
    return true;  // MCP params, when supplied, must be an object before cursor
  }
  // parsing.

  // tools/list uses opaque cursor pagination: the cursor encodes a position,
  // not a page number, and an invalid cursor is rejected as -32602 (Invalid
  // params). See server/utilities/pagination.md.
  int startIndex = 0;
  int limit = 0;
  if (!McpWireProtocol::decodePageWindow(params, response, startIndex, limit)) {
    return true;
  }

  const std::vector<std::shared_ptr<const ToolDefinition>> definitions =
      snapshotToolDefinitions();

  jsoncons::json toolsArray(jsoncons::json_array_arg);
  int i = 0;
  for (const auto &definition : definitions) {
    if (!definition || !definition->tool) {
      continue;
    }
    const std::shared_ptr<Tool> &tool = definition->tool;
    if (i >= startIndex && i < startIndex + limit) {
      jsoncons::json toolJson;
      toolJson["name"] = tool->getName();
      toolJson["description"] = tool->getDescription();

      // Required MCP tool fields.
      toolJson["inputSchema"] = definition->inputSchema;

      // Optional MCP tool fields.
      CppMcpServer::appendCommonMetadata(toolJson, *tool);

      if (definition->outputSchema.is_object()) {
        toolJson["outputSchema"] = definition->outputSchema;
      }

      if (!definition->annotations.empty()) {
        toolJson["annotations"] = definition->annotations;
      }

      const jsoncons::json execution =
          makeToolExecution(definition->taskSupport);
      if (execution.is_object() && !execution.empty()) {
        toolJson["execution"] = execution;
      }

      toolsArray.push_back(toolJson);
    }
    i++;
  }

  result["tools"] = toolsArray;
  // Only emit nextCursor when more tools remain; a missing cursor signals
  // end-of-results to the client (clients treat the cursor as opaque). See
  // server/utilities/pagination.md.
  McpWireProtocol::emitNextCursor(result, startIndex, limit, i);
  // tools/list is cacheable (SEP-2549). The advertised set may vary by
  // authorization, so scope to "private" when the request is authenticated.
  McpWireProtocol::applyCacheHints(
      result,
      /*ttl_ms=*/0, ctx.principal.empty() ? "public" : "private");
  return true;
}

bool ToolsHandler::handleToolsCall(const WireRequestContext &ctx,
                                   const jsoncons::json &request,
                                   jsoncons::json &response,
                                   jsoncons::json &result) {
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::ToolsCall)) ||
      !McpWireProtocol::requireStringParam(
          params, "name", response,
          CppMcp::toString(CppMcp::MethodNames::ToolsCall))) {
    return true;  // Validate required tool name before registry lookup so
                  // malformed input is not reported as not-found.
  }
  std::string name = params["name"].as<std::string>();
  if (params.contains("arguments") && !params["arguments"].is_object()) {
    McpWireProtocol::setInvalidParams(
        response, "Invalid params: tools/call arguments must be an object");
    return true;  // Tool arguments are schema objects; reject arrays/scalars
                  // before execution.
  }
  const jsoncons::json arguments = params.contains("arguments")
                                       ? params["arguments"]
                                       : jsoncons::json::object();

  // MRTR retry inputs (mrtr.md). Both are optional; when present they must be
  // well-shaped, otherwise this is a protocol error (-32602).
  std::map<std::string, jsoncons::json> input_responses;
  std::optional<std::string> request_state;
  if (!McpWireProtocol::parseMrtrRetryInputs(params, response, input_responses,
                                             request_state)) {
    return true;
  }
  const bool client_supports_tasks = ctx.clientSupportsTasks();

  const std::shared_ptr<const ToolDefinition> definition =
      findToolDefinition(name);
  if (definition && definition->tool) {
    // SEP-2663: the SERVER decides whether to run as a task (there is no
    // `task` param). It runs a task when the tool's taskSupport is
    // optional/required AND the client declared the tasks extension. A
    // "required" tool with no tasks-capable client is rejected with -32021.
    const std::optional<CppMcp::TaskSupport> task_support =
        definition->taskSupport;
    if (task_support == CppMcp::TaskSupport::Required &&
        !client_supports_tasks) {
      jsoncons::json required(jsoncons::json_object_arg);
      required["extensions"][CppMcp::kExtensionTasks] =
          jsoncons::json::object();
      McpWireProtocol::setMissingRequiredClientCapability(
          response, "Tool requires the tasks extension: " + name,
          std::move(required));
      return true;
    }
    const bool run_as_task = client_supports_tasks &&
                             (task_support == CppMcp::TaskSupport::Required ||
                              task_support == CppMcp::TaskSupport::Optional);

    // Validate arguments against the tool's input schema. Per the MCP tools
    // spec, input validation failures are tool execution errors reported via
    // result.isError (so the model can self-correct), not protocol errors.
    std::string validation_error;
    if (!validateJsonAgainstBasicSchema(arguments, definition->inputSchema,
                                        validation_error)) {
      jsoncons::json contentItem(jsoncons::json_object_arg);
      contentItem["type"] = CppMcp::toString(CppMcp::ContentType::Text);
      contentItem["text"] =
          "Invalid arguments: tool arguments do not match inputSchema: " +
          validation_error;
      result = jsoncons::json::object();
      result["isError"] = true;
      result["content"] = jsoncons::json::array({contentItem});
      return true;
    }

    if (run_as_task) {
      createToolTask(ctx, arguments, definition, response, result);
      return true;
    }
    executeToolSync(ctx, definition, arguments, input_responses,
                    std::move(request_state), response, result);
    return true;
  }

  // Unknown tool is a protocol error (-32602), not a tool execution error:
  // the model cannot self-correct a name that does not exist.
  McpWireProtocol::setInvalidParams(response, "Tool not found: " + name);
  return true;
}

void ToolsHandler::executeToolSync(
    const WireRequestContext &ctx,
    const std::shared_ptr<const ToolDefinition> &definition,
    const jsoncons::json &arguments,
    const std::map<std::string, jsoncons::json> &input_responses,
    std::optional<std::string> request_state, jsoncons::json &response,
    jsoncons::json &result) {
  const std::shared_ptr<Tool> &tool = definition->tool;
  trackToolCallStart(ctx.id, tool);
  struct ToolCallCleanup {
    ToolsHandler *handler;
    jsoncons::json request_id;
    ~ToolCallCleanup() {
      if (handler) {
        handler->trackToolCallEnd(request_id);
      }
    }
  } cleanup{this, ctx.id};  // RAII cleanup prevents stale cancellation state if
                            // execute() throws.
  try {
    CppMcp::InputContext ictx = McpWireProtocol::makeInputContext(
        ctx, input_responses, std::move(request_state));
    const std::string arguments_jsonObj = CppMcp::jsonObjFromJson(arguments);
    const auto tool_result = tool->execute(ictx, arguments_jsonObj);

    if (std::holds_alternative<CppMcp::InputRequiredResult>(tool_result)) {
      (void)McpWireProtocol::writeInputRequiredResult(
          std::get<CppMcp::InputRequiredResult>(tool_result), ictx, response,
          result);
      return;
    }

    if (!serializeToolResult(std::get<CppMcp::CallToolResult>(tool_result),
                             result)) {
      McpWireProtocol::setError(response,
                                CppMcp::JsonRpcErrorCode::InternalError,
                                "Tool returned an invalid CallToolResult");
      result = jsoncons::json::object();
      return;
    }
    const jsoncons::json &out_schema = definition->outputSchema;
    const bool tool_reported_error =
        result.is_object() && result.get_value_or<bool>("isError", false);
    if (!tool_reported_error && !out_schema.is_null() && result.is_object()) {
      // When a tool declares an outputSchema the server MUST emit conforming
      // structuredContent; a missing or non-conforming value is the server's
      // fault, so it surfaces as a protocol-level -32603 (Internal error), not
      // a tool execution error. See server/tools.md (Output Schema).
      std::string output_error;
      if (!result.contains("structuredContent")) {
        McpWireProtocol::setError(
            response, CppMcp::JsonRpcErrorCode::InternalError,
            "Tool declared an outputSchema but returned no structuredContent");
        result = jsoncons::json::object();
      } else if (!validateJsonAgainstBasicSchema(result["structuredContent"],
                                                 out_schema, output_error)) {
        McpWireProtocol::setError(response,
                                  CppMcp::JsonRpcErrorCode::InternalError,
                                  "Tool returned structuredContent that does "
                                  "not match outputSchema: " +
                                      output_error);
        result = jsoncons::json::object();
      }
    }
  } catch (const std::exception &) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Tool execution failed");
  } catch (...) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Tool execution failed");
  }
}

}  // namespace CppMcpServer
