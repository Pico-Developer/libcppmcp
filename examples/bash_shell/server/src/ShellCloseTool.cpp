// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellCloseTool.h"

#include "ShellFeatureHelper.h"

#include <jsoncons/json.hpp>
#include <utility>

namespace McpShellServerExample {

namespace {
CppMcpServer::Tool::Params makeCloseParams() {
  CppMcpServer::Tool::Params params;
  params.name = "shell_close";
  params.description =
      "Close an existing bash shell session. Use this to clean up "
      "shell resources.";

  // Equivalent ToolHelper construction after including
  // "server/helper/ToolHelper.h":
  // CppMcpServer::ToolHelper::Property shell_id;
  // shell_id.name = "shellId";
  // shell_id.required = true;
  // params.inputSchema_jsonObj =
  //     CppMcpServer::ToolHelper::objectSchemaJsonObj({shell_id}, true);
  // Passing true preserves this raw schema's default acceptance of additional
  // properties.
  params.inputSchema_jsonObj = std::string{R"({
    "type": "object",
    "properties": {"shellId": {"type": "string"}},
    "required": ["shellId"]
  })"};
  return params;
}
}  // namespace

// ShellCloseTool
// ============================================================================

// ShellCloseTool::ShellCloseTool
// ---------------------------------------------------------------------------
ShellCloseTool::ShellCloseTool(std::shared_ptr<ShellManager> manager)
    : CppMcpServer::Tool(makeCloseParams()), manager_(std::move(manager)) {}

// ShellCloseTool::execute
// ---------------------------------------------------------------------------
std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ShellCloseTool::execute(const CppMcp::InputContext &ctx,
                        const std::string &arguments_jsonObj) {
  // For one primitive field, the JSON-neutral alternative after including
  // "common/helper/JsonHelper.h" is:
  // const std::string shell_id =
  //     CppMcp::JsonHelper::stringMember(arguments_jsonObj, "shellId")
  //         .value_or(std::string());
  const jsoncons::json parsed = jsoncons::json::parse(arguments_jsonObj);
  const std::string shell_id =
      parsed.get_value_or<std::string>("shellId", std::string(""));
  const std::string internal_shell_id =
      ShellFeatureHelper::addClientPrefix(shell_id, ctx.principal);
  if (manager_->closeShell(internal_shell_id)) {
    jsoncons::json result;
    result["shellId"] = shell_id;
    result["status"] = "closed";
    return CppMcp::CallToolResult::makeText("Closed shell " + shell_id,
                                            result.to_string());
  }

  return CppMcp::CallToolResult::makeText("Shell not found: " + shell_id,
                                          std::nullopt, true);
}

}  // namespace McpShellServerExample
