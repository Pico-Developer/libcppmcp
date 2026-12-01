// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellCreateTool.h"

#include "ShellFeatureHelper.h"

#include <jsoncons/json.hpp>

namespace McpShellServerExample {

namespace {
CppMcpServer::Tool::Params makeCreateParams() {
  CppMcpServer::Tool::Params params;
  params.name = "shell_create";
  params.description =
      "Create a new interactive bash shell session. Start here to "
      "run bash commands.";
  // Advertise an empty object schema: the tool takes no arguments --
  // server/tools.md (inputSchema).
  // A stricter alternative after including "server/helper/ToolHelper.h" is:
  // params.inputSchema_jsonObj =
  //     CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
  // That helper emits:
  // {"additionalProperties":false,"properties":{},"type":"object"}
  // This example's raw schema deliberately accepts and ignores extra fields.
  params.inputSchema_jsonObj =
      std::string{R"({"type":"object","properties":{},"required":[]})"};
  return params;
}
}  // namespace

// ShellCreateTool
// ============================================================================

// ShellCreateTool::ShellCreateTool
// ---------------------------------------------------------------------------
ShellCreateTool::ShellCreateTool(std::shared_ptr<ShellManager> manager)
    : CppMcpServer::Tool(makeCreateParams()), manager_(std::move(manager)) {}

// ShellCreateTool::execute
// ---------------------------------------------------------------------------
std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ShellCreateTool::execute(const CppMcp::InputContext &ctx,
                         const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  const std::string internal_shell_id = manager_->createShell(ctx.principal);
  const std::string shell_id =
      ShellFeatureHelper::stripClientPrefix(internal_shell_id, ctx.principal);

  if (!shell_id.empty()) {
    jsoncons::json result;
    result["shellId"] = shell_id;
    result["status"] = "created";
    return CppMcp::CallToolResult::makeText("Created shell " + shell_id,
                                            result.to_string());
  }

  return CppMcp::CallToolResult::makeText("Failed to create shell",
                                          std::nullopt, true);
}

}  // namespace McpShellServerExample
