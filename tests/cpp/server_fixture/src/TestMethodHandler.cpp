// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Handler/MethodHandler.h"
#include "server/Handler/RequestContext.h"

#include "TestFixtures.h"
#include "TestSupport.h"

#include <memory>
#include <stdexcept>

namespace {
// Custom method handler
// ============================================================================

/// @brief Registers non-standard JSON-RPC methods outside the core MCP surface.
///
/// Exercises the extensibility path (custom methods registered via
/// MethodHandler): "test/echo" returns its params, and "test/emit_notification"
/// pushes a server->client notifications/test. Used by the client suite to test
/// SSE resumption and notification delivery.
class TestMethodHandler final : public CppMcpServer::MethodHandler {
 public:
  TestMethodHandler()
      : MethodHandler({"test/echo", "test/emit_notification", "test/emit_log",
                       "test/client_capabilities", "test/explicit_error",
                       "test/malformed_error_data", "test/throw_secret"}) {}

  Result handle(const CppMcpServer::RequestContext &ctx,
                const std::string &params_jsonObj) override {
    if (ctx.method == "test/echo") {
      return handleTestEcho(ctx, params_jsonObj);
    }
    if (ctx.method == "test/emit_notification") {
      return handleTestEmitNotification(ctx, params_jsonObj);
    }
    if (ctx.method == "test/emit_log") {
      return handleTestEmitLog(ctx);
    }
    if (ctx.method == "test/explicit_error") {
      return CppMcp::JsonRpcError{-32042, "Fixture extension error",
                                  R"({"reason":"expected"})"};
    }
    if (ctx.method == "test/malformed_error_data") {
      return CppMcp::JsonRpcError{-32043, "Malformed fixture error", "{"};
    }
    if (ctx.method == "test/throw_secret") {
      throw std::runtime_error("fixture-secret-must-not-leak");
    }
    return handleClientCapabilities(ctx);
  }

 private:
  Result handleTestEcho(const CppMcpServer::RequestContext &ctx,
                        const std::string &params_jsonObj) {
    jsoncons::json result(jsoncons::json_object_arg);
    result["ok"] = true;
    result["principal"] = ctx.principal;
    result["params"] = testParseJsonObject(params_jsonObj);
    return testJsonObject(result);
  }

  Result handleTestEmitNotification(const CppMcpServer::RequestContext &ctx,
                                    const std::string &params_jsonObj) {
    // Emit on this request's response stream (stateless model: the stream key
    // is the request id).
    sendNotification(ctx.streamKey, "notifications/test", params_jsonObj);
    jsoncons::json result(jsoncons::json_object_arg);
    result["ok"] = true;
    return testJsonObject(result);
  }

  Result handleTestEmitLog(const CppMcpServer::RequestContext &ctx) {
    jsoncons::json data(jsoncons::json_object_arg);
    data["message"] = "fixture log message";
    jsoncons::json result(jsoncons::json_object_arg);
    result["sent"] = sendLogMessage(ctx, CppMcp::LogLevel::Warning,
                                    "test.fixture", testJsonCompact(data));
    return testJsonObject(result);
  }

  Result handleClientCapabilities(const CppMcpServer::RequestContext &ctx) {
    jsoncons::json result(jsoncons::json_object_arg);
    result["roots"] = ctx.clientSupportsRoots();
    result["sampling"] = ctx.clientSupportsSampling();
    result["samplingTools"] = ctx.clientSupportsSamplingTools();
    result["elicitation"] = ctx.clientSupportsElicitation();
    result["tasks"] = ctx.clientSupportsTasks();
    const auto extension_meta =
        ctx.additionalMeta_jsonval.find("com.example/request");
    if (extension_meta != ctx.additionalMeta_jsonval.end()) {
      result["extensionMeta"] = jsoncons::json::parse(extension_meta->second);
    }
    return testJsonObject(result);
  }
};

}  // namespace

void registerTestMethodHandlers(CppMcpServer::MCPServer &server) {
  server.registerMethodHandler(std::make_shared<TestMethodHandler>());
}
