// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/MCPServer.h"
#include "server/Rpc/CompletionProvider.h"

#include "AnalyzeOutputPrompt.h"
#include "ShellCloseTool.h"
#include "ShellCreateTool.h"
#include "ShellExecuteTool.h"
#include "ShellListTool.h"
#include "ShellManager.h"
#include "ShellResourceProvider.h"
#include "ShellResourceTemplate.h"
#include "ShellUsageGuidePrompt.h"
#include "SystemInfoPrompt.h"

#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Main
// ============================================================================

namespace McpShellServerExample {

/// @brief Completes arguments of the `analyze_output` prompt.
///
/// Demonstrates completion/complete (server/utilities/completion.md) for a
/// ref/prompt: suggests common output sources for the `output` argument.
class AnalyzeOutputCompletionProvider final
    : public CppMcpServer::CompletionProvider {
 public:
  AnalyzeOutputCompletionProvider()
      : CppMcpServer::CompletionProvider(makeParams()) {}

  static CppMcpServer::CompletionProvider::Params makeParams() {
    CppMcpServer::CompletionProvider::Params params;
    params.kind = CppMcp::CompletionRefKind::Prompt;
    params.name = "analyze_output";
    params.description = "Suggested values for analyze_output arguments";
    return params;
  }

  CppMcp::CompletionResult complete(
      const std::string &principal_key, const std::string &argument_name,
      const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments) override {
    (void)principal_key;
    (void)context_arguments;
    CppMcp::CompletionResult result;
    if (argument_name == "output") {
      static const std::vector<std::string> kHints = {
          "last command output", "error log", "stdout", "stderr"};
      // CompletionHelper::prefixMatches(kHints, argument_value) is the
      // convenience alternative. The loop below shows the manual result shape
      // and prefix comparison used when an application needs custom filtering.
      for (const std::string &hint : kHints) {
        if (argument_value.empty() || hint.rfind(argument_value, 0) == 0) {
          result.values.push_back(hint);
        }
      }
    }
    return result;
  }
};

}  // namespace McpShellServerExample

/**
 * @brief Entry point for the MCP Bash Shell Server.
 *
 * Selects the transport via `ServerCreateInfo::transportKind`
 * Stdio/StreamableHttp/Custom) passed to the MCPServer constructor:
 * - STDIO transport (default)
 * - HTTP transport (`--http`)
 *
 * Usage:
 *   `mcp_bash_server [--stdio] [--http] [--port PORT]`
 */
int main(int argc, char **argv) {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "MCP Bash Shell Server";
  info.implementation.version = "0.1.0";
  // Bash-specific server/discover instructions live in the embedding server,
  // not the generic library.
  info.instructions = "Bash shell MCP server capabilities.";

  // Basic argument parsing: map flags onto the create-info transport fields.
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
    } else if (a == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
    } else if (a == "--port" && i + 1 < argc) {
      info.port = std::atoi(argv[++i]);
    }
  }

  // Create a Shell Manager
  auto manager = std::make_shared<McpShellServerExample::ShellManager>();

  // Configure the core MCP server from the create-info.
  CppMcpServer::MCPServer server(std::move(info));

  // Register every capability with server.registerObject(...); the concrete
  // type routes to the right MCP surface automatically.

  // Tools (exposed via tools/list and invoked via tools/call) --
  // server/tools.md.
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellCreateTool>(manager));
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellExecuteTool>(
          manager, [&server]() {
            server.broadcastNotification(
                CppMcp::kCapabilityResources,
                CppMcp::toString(
                    CppMcp::MethodNames::NotificationsResourcesListChanged));
          }));
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellCloseTool>(manager));
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellListTool>(manager));

  // Prompts (exposed via prompts/list and fetched via prompts/get) --
  // server/prompts.md.
  server.registerObject(
      std::make_shared<McpShellServerExample::AnalyzeOutputPrompt>());
  server.registerObject(
      std::make_shared<McpShellServerExample::SystemInfoPrompt>());
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellUsageGuidePrompt>());
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellResourcesGuidePrompt>());
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellPromptTemplate>());

  // A completion provider (exposed via completion/complete) --
  // server/utilities/completion.md.
  server.registerObject(
      std::make_shared<
          McpShellServerExample::AnalyzeOutputCompletionProvider>());

  // Dynamic resources: files are derived from active shells' working
  // directories, so the listing is computed per request rather than statically
  // declared -- server/resources.md.
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellResourceProvider>(manager));

  // Resource templates (advertised via resources/templates/list) --
  // server/resources.md.
  server.registerObject(
      std::make_shared<McpShellServerExample::ShellResourceTemplate>());

  // Block and run the server loop
  server.start();

  return 0;
}
