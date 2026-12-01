// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "SystemInfoPrompt.h"

namespace McpShellServerExample {

namespace {
CppMcp::GetPromptResult textPromptResult(std::string description,
                                         std::string text) {
  CppMcp::GetPromptResult result;
  result.description = std::move(description);
  result.messages.push_back(
      CppMcp::PromptMessage{CppMcp::MessageRole::User,
                            CppMcp::ContentBlock::makeText(std::move(text))});
  return result;
}

CppMcpServer::Prompt::Params makeSystemInfoParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "system_info_script";
  params.description =
      "Provide a bash script to collect general system information "
      "(run via shell tools).";
  return params;
}
}  // namespace

// SystemInfoPrompt
// ============================================================================

// SystemInfoPrompt::SystemInfoPrompt
// ---------------------------------------------------------------------------
SystemInfoPrompt::SystemInfoPrompt()
    : CppMcpServer::Prompt(makeSystemInfoParams()) {}

// SystemInfoPrompt::get
// ---------------------------------------------------------------------------
std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
SystemInfoPrompt::get(const CppMcp::InputContext &ctx,
                      const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  (void)arguments;
  // Alternative after including "server/helper/PromptHelper.h":
  // return CppMcpServer::PromptHelper::textResult(
  //     CppMcp::MessageRole::User, script_text,
  //     std::string("Generate a system info bash script"));
  // textPromptResult shows the equivalent manual typed construction.
  return textPromptResult(
      "Generate a system info bash script",
      "Collect system information using the server's tools:\n\n"
      "1) Call `shell_create` to get a `shellId`.\n"
      "2) Call `shell_execute` with the script below as "
      "`command` (use MCP task execution for deferred runs).\n"
      "3) Use the `analyze_output` prompt to summarize the "
      "results and highlight anything suspicious.\n\n"
      "```bash\n"
      "set -e\n"
      "echo \"--- OS Info ---\"\n"
      "uname -a\n"
      "echo \"\"\n"
      "echo \"--- CPU Info ---\"\n"
      "sysctl -n machdep.cpu.brand_string 2>/dev/null || lscpu "
      "2>/dev/null || true\n"
      "echo \"\"\n"
      "echo \"--- Memory Info ---\"\n"
      "vm_stat 2>/dev/null || free -m 2>/dev/null || grep "
      "MemTotal /proc/meminfo 2>/dev/null || true\n"
      "echo \"\"\n"
      "echo \"--- Disk Space ---\"\n"
      "df -h\n"
      "```");
}

}  // namespace McpShellServerExample
