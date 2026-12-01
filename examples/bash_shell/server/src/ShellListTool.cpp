// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellListTool.h"

#include <jsoncons/json.hpp>

namespace McpShellServerExample {

namespace {
CppMcpServer::Tool::Params makeListParams() {
  CppMcpServer::Tool::Params params;
  params.name = "shell_list";
  params.description = "List active bash shell sessions created by you.";
  // A stricter alternative after including "server/helper/ToolHelper.h" is:
  // params.inputSchema_jsonObj =
  //     CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
  // It emits:
  // {"additionalProperties":false,"properties":{},"type":"object"}
  params.inputSchema_jsonObj =
      std::string{R"({"type":"object","properties":{},"required":[]})"};
  return params;
}
}  // namespace

// ShellListTool
// ============================================================================

// ShellListTool::ShellListTool
// ---------------------------------------------------------------------------
ShellListTool::ShellListTool(std::shared_ptr<ShellManager> manager)
    : CppMcpServer::Tool(makeListParams()), manager_(std::move(manager)) {}

// ShellListTool::execute
// ---------------------------------------------------------------------------
std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ShellListTool::execute(const CppMcp::InputContext &ctx,
                       const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  std::vector<std::string> shell_ids;
  std::vector<bool> active_status;
  manager_->listShells(shell_ids, active_status);

  jsoncons::json result;
  jsoncons::json shells(jsoncons::json_array_arg);
  const std::string owner_prefix = ctx.principal + "_";

  // Only expose shells owned by the current principal/request owner: internal
  // ids are prefixed with the owner key, so a prefix match enforces isolation.
  // The public id returned to the client has that prefix stripped off.
  for (size_t i = 0; i < shell_ids.size(); ++i) {
    if (shell_ids[i].find(owner_prefix) == 0) {
      jsoncons::json shell_info;
      shell_info["id"] = shell_ids[i].substr(owner_prefix.length());
      shell_info["active"] = static_cast<bool>(active_status[i]);
      shells.push_back(shell_info);
    }
  }

  result["shells"] = shells;
  result["count"] = shells.size();
  const std::string serialized = result.to_string();
  return CppMcp::CallToolResult::makeText(serialized, serialized);
}

}  // namespace McpShellServerExample
