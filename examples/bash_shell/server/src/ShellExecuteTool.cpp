// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellExecuteTool.h"

#include "ShellFeatureHelper.h"

#include <jsoncons/json.hpp>
#include <utility>

namespace McpShellServerExample {

namespace {
std::string makeExecuteInputSchema() {
  // ToolHelper can build the same common object schema after including
  // "server/helper/ToolHelper.h":
  // CppMcpServer::ToolHelper::Property shell_id;
  // shell_id.name = "shellId";
  // shell_id.required = true;
  // CppMcpServer::ToolHelper::Property command;
  // command.name = "command";
  // command.required = true;
  // return CppMcpServer::ToolHelper::objectSchemaJsonObj(
  //     {shell_id, command}, true);
  return std::string{R"({
    "type": "object",
    "properties": {
      "shellId": {"type": "string"},
      "command": {"type": "string"}
    },
    "required": ["shellId", "command"]
  })"};
}

CppMcpServer::Tool::Params makeExecuteParams() {
  CppMcpServer::Tool::Params params;
  params.name = "shell_execute";
  params.description =
      "Execute a command in an existing bash shell session. Use "
      "shell_create first to get a shellId.";
  params.inputSchema_jsonObj = makeExecuteInputSchema();
  params.taskSupport = CppMcp::TaskSupport::Optional;
  return params;
}
}  // namespace

// ShellExecuteTool
// ============================================================================

ShellExecuteTool::ShellExecuteTool(std::shared_ptr<ShellManager> manager,
                                   ResourcesChangedCallback resources_changed)
    : CppMcpServer::Tool(makeExecuteParams()),
      manager_(std::move(manager)),
      resources_changed_(std::move(resources_changed)) {}

// ShellExecuteTool::execute
// ---------------------------------------------------------------------------

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ShellExecuteTool::execute(const CppMcp::InputContext &ctx,
                          const std::string &arguments_jsonObj) {
  // After including "common/helper/JsonHelper.h", JsonHelper is an alternative
  // for these two primitive fields:
  // const auto shell_id =
  //     CppMcp::JsonHelper::stringMember(arguments_jsonObj, "shellId");
  // const auto command =
  //     CppMcp::JsonHelper::stringMember(arguments_jsonObj, "command");
  // This example parses once because it reads both fields and already uses
  // jsoncons to build the structured result below.
  const jsoncons::json parsed = jsoncons::json::parse(arguments_jsonObj);
  const std::string shell_id =
      parsed.get_value_or<std::string>("shellId", std::string(""));
  const std::string internal_shell_id =
      ShellFeatureHelper::addClientPrefix(shell_id, ctx.principal);

  // Check if the shell exists before attempting to execute
  if (!manager_->getShell(internal_shell_id)) {
    return CppMcp::CallToolResult::makeText("Shell not found: " + shell_id,
                                            std::nullopt, true);
  }

  const std::string command =
      parsed.get_value_or<std::string>("command", std::string(""));
  std::string error;

  // Normal execution returns the full output in the tool response. When the
  // client has declared the tasks extension, the server will transparently
  // execute this tool as a task since taskSupport is advertised as "optional"
  // -- basic/utilities/tasks.md.
  const std::string output =
      manager_->executeCommand(internal_shell_id, command, error);

  // The shell command may have changed the shell's working directory or
  // modified files, so the set of files exposed as resources can change. Emit a
  // list-changed notification so clients refresh `resources/list` --
  // server/resources.md (List Changed Notification).
  if (resources_changed_) {
    resources_changed_();
  }

  if (!error.empty()) {
    return CppMcp::CallToolResult::makeText(error, std::nullopt, true);
  }
  jsoncons::json result;
  result["shellId"] = shell_id;
  result["output"] = output;
  result["status"] = "executed";
  return CppMcp::CallToolResult::makeText(
      output.empty() ? std::string("Command completed with no output.")
                     : output,
      result.to_string());
}

}  // namespace McpShellServerExample
