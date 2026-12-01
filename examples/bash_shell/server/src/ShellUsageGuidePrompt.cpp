// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellUsageGuidePrompt.h"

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

std::string argumentOr(const std::map<std::string, std::string> &arguments,
                       const char *key, const std::string &fallback = {}) {
  const auto found = arguments.find(key);
  return found == arguments.end() ? fallback : found->second;
}

CppMcpServer::Prompt::Params makeUsageGuideParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "shell_usage_guide";
  params.description = "How to correctly sequence and use shell tools.";
  return params;
}

CppMcpServer::Prompt::Params makeResourcesGuideParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "shell_resources_guide";
  params.description =
      "How to discover and read resources exposed by the shell server.";
  return params;
}

CppMcpServer::Prompt::Params makePromptTemplateParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "shell_prompt_template";
  params.description =
      "Template prompt for executing user-provided code via shell tools.";

  // Declared arguments are surfaced in prompts/list so clients know which
  // inputs to supply (and which are required) when calling prompts/get --
  // server/prompts.md.
  params.arguments = {
      CppMcpServer::Prompt::PromptArgument{
          "code",
          "Code snippet to execute. Provide the exact text to run.",
          true,
      },
      CppMcpServer::Prompt::PromptArgument{
          "language",
          "Language/runtime selector (e.g. bash, sh, python, node). Used to "
          "choose how to run the code.",
          false,
      },
      CppMcpServer::Prompt::PromptArgument{
          "shellId",
          "Existing shell id to use. If omitted, create a new shell.",
          false,
      },
      CppMcpServer::Prompt::PromptArgument{
          "async",
          "Whether to prefer MCP task execution for long-running commands. The "
          "server decides task mode when the client declares the tasks "
          "extension.",
          false,
      },
  };
  return params;
}
}  // namespace

// ShellUsageGuidePrompt
// ============================================================================

// ShellUsageGuidePrompt::ShellUsageGuidePrompt
// ---------------------------------------------------------------------------
ShellUsageGuidePrompt::ShellUsageGuidePrompt()
    : CppMcpServer::Prompt(makeUsageGuideParams()) {}

// ShellUsageGuidePrompt::get
// ---------------------------------------------------------------------------
std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
ShellUsageGuidePrompt::get(
    const CppMcp::InputContext &ctx,
    const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  (void)arguments;
  // After including "server/helper/PromptHelper.h",
  // PromptHelper::textResult(...) can replace textPromptResult(...) when the
  // application wants the convenience helper instead of manual construction.
  return textPromptResult(
      "Guide for using shell tools",
      "Use these tools in this order (tool names are exact):\n\n"
      "1) Create a shell\n"
      "- Call `shell_create` once. It returns `shellId` (e.g. `shell_1`).\n\n"
      "2) Run commands (synchronous)\n"
      "- Use `shell_execute` with `{ shellId, command }`.\n"
      "- This is synchronous: it returns the full output in the tool "
      "result.\n\n"
      "3) Run long commands as MCP tasks\n"
      "- Use the same `shell_execute` tool. In MCP 2026-07-28 the server "
      "decides when to return a task; the client must declare the "
      "`io.modelcontextprotocol/tasks` extension in request `_meta`.\n"
      "- The server returns a task immediately; poll `tasks/get` until the "
      "task reaches `completed` and read the final `result`.\n\n"
      "4) Discover and clean up shells\n"
      "- Use `shell_list` to see open shells.\n"
      "- Always call `shell_close` with `{ shellId }` when done.\n\n"
      "Notes:\n"
      "- Use `prompts/get` with `analyze_output` to summarize or troubleshoot "
      "command output.\n"
      "- Resources come from shells: call `shell_create` first, then "
      "`resources/list` / `resources/read` to inspect files from each shell's "
      "current working directory.");
}

// ShellResourcesGuidePrompt
// ============================================================================

// ShellResourcesGuidePrompt::ShellResourcesGuidePrompt
// ---------------------------------------------------------------------------
ShellResourcesGuidePrompt::ShellResourcesGuidePrompt()
    : CppMcpServer::Prompt(makeResourcesGuideParams()) {}

// ShellResourcesGuidePrompt::get
// ---------------------------------------------------------------------------
std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
ShellResourcesGuidePrompt::get(
    const CppMcp::InputContext &ctx,
    const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  (void)arguments;
  return textPromptResult(
      "Guide for resources/list + resources/read",
      "Important: resources are derived from active shells.\n"
      "- You must create at least one shell first using `shell_create`.\n"
      "- `resources/list` enumerates regular files from each active shell's "
      "current working directory owned by the current principal/request "
      "owner.\n\n"
      "How to use resources:\n"
      "1) Call `shell_create` to get a `shellId`.\n"
      "2) (Optional) Use `shell_execute` to `cd` into the directory you care "
      "about.\n"
      "3) Call `resources/list` to enumerate available resources.\n"
      "4) Pick a `uri` from the list (URIs are prefixed with "
      "`shell://<shellId>`).\n"
      "5) Call `resources/read` with `{ uri }` to fetch the contents.\n\n"
      "If `resources/list` is empty:\n"
      "- Ensure your shell is still active (`shell_list`).\n"
      "- Ensure the shell's working directory contains regular files.");
}

// ShellPromptTemplate
// ============================================================================

ShellPromptTemplate::ShellPromptTemplate()
    : CppMcpServer::Prompt(makePromptTemplateParams()) {}

std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
ShellPromptTemplate::get(const CppMcp::InputContext &ctx,
                         const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  const std::string code = argumentOr(arguments, "code");
  const std::string language = argumentOr(arguments, "language");
  const std::string shell_id = argumentOr(arguments, "shellId");
  const std::string async_value = argumentOr(arguments, "async", "false");
  const bool use_async = async_value == "true" || async_value == "1";
  // Keep this prompt actionable: it tells the LLM which MCP tools to call and
  // how to format code safely.
  std::string text;
  text +=
      "You can execute code using the MCP shell tools. Follow these rules "
      "strictly:\n";
  text +=
      "- Only use the provided shell tools (shell_create, shell_execute, "
      "shell_list, shell_close).\n";
  text +=
      "- If you do not have a shell id, call shell_create first and keep "
      "the returned shellId.\n";
  text +=
      "- Prefer writing multi-line code via a single heredoc to avoid "
      "quoting bugs (use cat <<'EOF' ... EOF).\n";
  text +=
      "- For long-running commands, use a client that declares the "
      "io.modelcontextprotocol/tasks extension; the server decides whether "
      "to return a task handle.\n";
  text +=
      "- After running commands that may change working directory or files, "
      "the server emits resources list change notifications automatically.\n\n";

  if (!shell_id.empty()) {
    text += "Use this existing shellId: `" + shell_id + "`.\n\n";
  } else {
    text += "No shellId provided: create one via `shell_create`.\n\n";
  }

  text += "Execution mode: ";
  text += use_async ? "task preferred (call `shell_execute`, then poll "
                      "tasks/get if a task is returned)"
                    : "sync (use `shell_execute`)";
  text += ".\n\n";

  if (!language.empty()) {
    text += "Language hint: `" + language + "`.\n\n";
  }

  // Suggest concrete run strategies for common languages.
  text += "Recommended command construction:\n";
  text += "- For bash/sh: write to a temp file and run it with bash.\n";
  text += "  Example command:\n";
  text += "  `cat <<'EOF' > /tmp/snippet.sh\n...\nEOF\nbash /tmp/snippet.sh`\n";
  text += "- For python: run via stdin.\n";
  text += "  Example command: `python3 - <<'PY'\n...\nPY`\n";
  text += "- For node: run via stdin.\n";
  text += "  Example command: `node - <<'JS'\n...\nJS`\n\n";

  text += "Code to execute (verbatim):\n";
  text += "```\n";
  text += code;
  text += "\n```\n\n";

  text +=
      "Now perform the tool calls to execute the code. If execution fails, "
      "capture the output and return a concise diagnosis and the exact "
      "retry command.\n";

  return textPromptResult("Execute code via shell tools", std::move(text));
}

}  // namespace McpShellServerExample
