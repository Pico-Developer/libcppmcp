// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
//
// Smallest possible MCP server: one Tool, `say_hello`, that returns
// "Hello " + the caller's `name`. Links only CppMcp (no JSON library).
#include "common/helper/JsonHelper.h"
#include "server/MCPServer.h"
#include "server/Rpc/Tool.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace {

// The single Tool. `execute` reads the string argument `name` and returns
// "Hello <name>" as plain text content.
class SayHelloTool final : public CppMcpServer::Tool {
 public:
  SayHelloTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    // JsonHelper reads one string field without needing a JSON library.
    const std::optional<std::string> name =
        CppMcp::JsonHelper::stringMember(arguments_jsonObj, "name");
    if (!name.has_value()) {
      return CppMcp::CallToolResult::makeText("Missing string argument 'name'",
                                              std::nullopt, /*isError=*/true);
    }
    return CppMcp::CallToolResult::makeText("Hello " + *name);
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "say_hello";
    params.description = "Returns 'Hello ' followed by the given name.";
    params.inputSchema_jsonObj = R"({
      "type": "object",
      "properties": {"name": {"type": "string"}},
      "required": ["name"],
      "additionalProperties": false
    })";
    return params;
  }
};

}  // namespace

int main() {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "hello-server";  // version defaults to 0.0.1
  info.transportKind = CppMcp::TransportKind::Stdio;

  CppMcpServer::MCPServer server(std::move(info));
  server.registerObject(std::make_shared<SayHelloTool>());
  server.start();  // Blocks, serving newline-delimited JSON-RPC on stdio.
  return 0;
}
