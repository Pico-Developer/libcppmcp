// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
//
// "Hello Universe" server over Streamable HTTP. Exposes one Tool,
// `say_hello_universe`, that returns "Hello Universe " + the caller's `name`.
// Uses the server helpers (ToolHelper to build the input schema, JsonHelper to
// read the argument) instead of hand-written JSON. Links only CppMcp.
#include "common/helper/JsonHelper.h"
#include "server/MCPServer.h"
#include "server/Rpc/Tool.h"
#include "server/helper/ToolHelper.h"

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace {

class SayHelloUniverseTool final : public CppMcpServer::Tool {
 public:
  SayHelloUniverseTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    // JsonHelper reads one string field without a JSON library.
    const std::optional<std::string> name =
        CppMcp::JsonHelper::stringMember(arguments_jsonObj, "name");
    if (!name.has_value()) {
      return CppMcp::CallToolResult::makeText("Missing string argument 'name'",
                                              std::nullopt, /*isError=*/true);
    }
    return CppMcp::CallToolResult::makeText("Hello Universe " + *name);
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "say_hello_universe";
    params.description =
        "Returns 'Hello Universe ' followed by the given name.";
    // ToolHelper builds the input schema from a property list instead of a
    // hand-written JSON Schema string.
    CppMcpServer::ToolHelper::Property name;
    name.name = "name";
    name.type = CppMcpServer::ToolHelper::PropertyType::String;
    name.description = "The name to greet.";
    name.required = true;
    params.inputSchema_jsonObj =
        CppMcpServer::ToolHelper::objectSchemaJsonObj({name});
    return params;
  }
};

int parsePort(int argc, char **argv) {
  // Optional "--port N"; defaults to 8080.
  for (int index = 1; index + 1 < argc; ++index) {
    if (std::string(argv[index]) == "--port") {
      return std::atoi(argv[index + 1]);
    }
  }
  return 8080;
}

}  // namespace

int main(int argc, char **argv) {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "hello-universe-server";  // version defaults
  info.transportKind = CppMcp::TransportKind::StreamableHttp;
  info.port = parsePort(argc, argv);

  CppMcpServer::MCPServer server(std::move(info));
  server.registerObject(std::make_shared<SayHelloUniverseTool>());
  server.start();  // Blocks, serving MCP over HTTP POST at /mcp.
  return 0;
}
