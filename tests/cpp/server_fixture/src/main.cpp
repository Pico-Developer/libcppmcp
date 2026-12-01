// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
// testMcpServer fixture entrypoint.

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Transport/MCPOAuth.h"

#include "TestFixtures.h"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

std::vector<std::string> splitScopes(const std::string &value) {
  std::vector<std::string> scopes;
  std::istringstream stream(value);
  std::string scope;
  while (stream >> scope) {
    scopes.push_back(scope);
  }
  return scopes;
}

}  // namespace

int main(int argc, char **argv) {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "MCP Test Server";
  info.implementation.version = "0.1.0";
  // Optional serverInfo (Implementation) metadata.
  info.implementation.title = "MCP Test Server";
  info.implementation.description = "Fixture server for MCP client e2e tests.";
  info.implementation.websiteUrl = "https://example.invalid/mcp-test-server";
  int port = 8081;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--selftest") {
      // Transport-free server-side unit checks (MRTR requestState crypto).
      return runServerSelfTests();
    } else if (a == "--dump-server-helper-models") {
      if (runServerHelperTests() != 0) {
        return 1;
      }
      std::cout << serverHelperSchemaInstances() << '\n';
      return 0;
    } else if (a == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
    } else if (a == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
    } else if (a == "--port" && i + 1 < argc) {
      port = std::atoi(argv[++i]);
    }
  }
  info.port = port;

  if (std::getenv("MCP_TEST_ENABLE_RATE_LIMIT") ||
      std::getenv("MCP_TEST_ENABLE_OBJECT_RATE_LIMIT")) {
    CppMcpServer::RateLimitConfig config;
    config.enabled = true;
    config.scope = CppMcpServer::RateLimitScope::Principal;
    info.rateLimit = std::move(config);
  }

  // Test-only auth fixtures. Normal test-server runs leave these unset,
  // preserving default-allow behavior. Set MCP_TEST_AUTH_TOKEN to require
  // `Authorization: Bearer <token>` over HTTP; set MCP_TEST_AUTHZ_DENY_METHOD
  // to deny a specific JSON-RPC method.
  if (const char *token = std::getenv("MCP_TEST_AUTH_TOKEN")) {
    const std::string expected = std::string("Bearer ") + token;
    const char *configured_challenge = std::getenv("MCP_TEST_AUTH_CHALLENGE");
    const std::string challenge =
        configured_challenge != nullptr ? configured_challenge : "Bearer";
    info.authenticationCallback =
        [expected, challenge](const CppMcpServer::AuthContext &context) {
          if (context.transport == "http") {
            const auto it = context.headers.find("authorization");
            if (it == context.headers.end() || it->second != expected) {
              return CppMcpServer::AuthenticationResult::deny(
                  "Missing or invalid token", 401, challenge);
            }
          }
          return CppMcpServer::AuthenticationResult::allow("test-user");
        };
  }

  if (const char *denied_method = std::getenv("MCP_TEST_AUTHZ_DENY_METHOD")) {
    const std::string denied(denied_method);
    info.authorizationCallback =
        [denied](const CppMcpServer::AuthContext &context,
                 const CppMcpServer::AuthenticationResult &authentication) {
          (void)authentication;
          if (!denied.empty() && context.json_rpc_method == denied) {
            return CppMcpServer::AuthorizationResult::deny(
                "Forbidden by test authorization policy");
          }
          return CppMcpServer::AuthorizationResult::allow();
        };
  }

  if (std::getenv("MCP_TEST_ENABLE_OAUTH")) {
    CppMcpServer::OAuth::OAuthConfig oauth;
    oauth.resource =
        std::string("http://127.0.0.1:") + std::to_string(port) + "/mcp";
    oauth.authorization_servers = {"https://auth.example.invalid"};
    oauth.issuers = {"https://auth.example.invalid"};
    oauth.scopes_supported = {"mcp.read", "mcp.write", "tool.echo",
                              "resource.static", "prompt.hello"};
    const char *required = std::getenv("MCP_TEST_OAUTH_REQUIRED_SCOPES");
    oauth.required_scopes = splitScopes(required ? required : "mcp.read");
    oauth.method_scopes["tools/call"] = {"mcp.write"};
    if (const char *scope =
            std::getenv("MCP_TEST_OAUTH_TOOL_SCOPE_TEST_ECHO")) {
      oauth.tool_scopes["test_echo"] = splitScopes(scope);
    }
    if (const char *scope =
            std::getenv("MCP_TEST_OAUTH_RESOURCE_SCOPE_STATIC_TEXT")) {
      oauth.resource_scopes["test://static/text"] = splitScopes(scope);
    }
    if (const char *scope =
            std::getenv("MCP_TEST_OAUTH_PROMPT_SCOPE_TEST_HELLO")) {
      oauth.prompt_scopes["test_hello"] = splitScopes(scope);
    }
    CppMcpServer::OAuth::OAuthStaticKey key;
    key.kid = "test-key";
    const char *oauth_secret = std::getenv("MCP_TEST_OAUTH_HS256_SECRET");
    key.key = oauth_secret != nullptr ? oauth_secret
                                      : "0123456789abcdef0123456789abcdef";
    key.algorithm = "HS256";
    key.key_type = CppMcpServer::OAuth::OAuthKeyType::Symmetric;
    oauth.allowed_algorithms = {"HS256"};
    oauth.static_keys.push_back(key);
    info.oauth = std::move(oauth);
    if (std::getenv("MCP_TEST_OAUTH_AUTHN_ADD_SCOPES") != nullptr) {
      info.authenticationCallback = [](const CppMcpServer::AuthContext &) {
        return CppMcpServer::AuthenticationResult::allow(
            "callback-principal", R"({"source":"custom-callback"})",
            {"mcp.write"});
      };
    }
    if (const char *denied_method =
            std::getenv("MCP_TEST_OAUTH_ADDITIONAL_DENY_METHOD")) {
      const std::string denied(denied_method);
      info.authorizationCallback =
          [denied](const CppMcpServer::AuthContext &context,
                   const CppMcpServer::AuthenticationResult &) {
            if (!denied.empty() && context.json_rpc_method == denied) {
              return CppMcpServer::AuthorizationResult::deny(
                  "Forbidden by additional OAuth authorization policy");
            }
            return CppMcpServer::AuthorizationResult::allow();
          };
    }
  }

  CppMcpServer::MCPServer server(std::move(info));

  // Advertise a test experimental capability so spec-coverage can assert that
  // embedders can populate ServerCapabilities.experimental (schema.md).
  server.registerExperimentalCapability(
      "test.experimental",
      std::string{
          R"({"enabled":true,"description":"Fixture experimental capability for spec coverage."})"});

  if (std::getenv("MCP_TEST_ENABLE_RATE_LIMIT")) {
    CppMcpServer::RateLimitRule tools_call;
    tools_call.enabled = true;
    tools_call.capacity = 1;
    tools_call.refill_per_second = 0.0;
    tools_call.message = "Rate limit exceeded for tools/call";

    server.rateLimiter().setMethodRule(
        CppMcp::toString(CppMcp::MethodNames::ToolsCall), tools_call);
  }

  registerTestTools(server);
  registerTestPrompts(server);
  registerTestResources(server);
  registerTestCompletionProviders(server);
  registerTestMethodHandlers(server);

  server.start();
  return 0;
}
