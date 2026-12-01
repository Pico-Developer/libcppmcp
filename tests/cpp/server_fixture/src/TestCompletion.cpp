// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/CompletionProvider.h"

#include "TestFixtures.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
// Completion providers
// ============================================================================

/// @brief Completes the `name` argument of the `test_hello` prompt.
///
/// Backs completion/complete for ref/prompt (completion.md): returns
/// prefix-filtered candidate names and a total, exercising the 100-value cap
/// path indirectly.
class TestHelloCompletionProvider final
    : public CppMcpServer::CompletionProvider {
 public:
  TestHelloCompletionProvider()
      : CppMcpServer::CompletionProvider(makeParams()) {}

  CppMcp::CompletionResult complete(
      const std::string &principal_key, const std::string &argument_name,
      const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments) override {
    (void)principal_key;
    CppMcp::CompletionResult result;
    if (argument_name == "name") {
      static const std::vector<std::string> kNames = {
          "Alice", "Anna", "Andrew", "Bob", "Charlie", "world"};
      for (const std::string &name : kNames) {
        if (argument_value.empty() || name.rfind(argument_value, 0) == 0) {
          result.values.push_back(name);
        }
      }
      result.total = static_cast<std::int64_t>(result.values.size());
      const auto limit = context_arguments.find("limit");
      if (limit != context_arguments.end() && limit->second == "one" &&
          result.values.size() > 1) {
        result.values.resize(1);
        result.hasMore = true;
      }
    }
    result.meta_jsonObj = R"({"com.example/completion":"test_hello"})";
    return result;
  }

 private:
  static CppMcpServer::CompletionProvider::Params makeParams() {
    CppMcpServer::CompletionProvider::Params params;
    params.kind = CppMcp::CompletionRefKind::Prompt;
    params.name = "test_hello";
    params.description = "Completions for test_hello arguments";
    return params;
  }
};

/// @brief Completes the `name` argument of the templated_resource template.
///
/// Backs completion/complete for ref/resource (completion.md): matched by the
/// template's uriTemplate `test://templated/{name}`.
class TestTemplateCompletionProvider final
    : public CppMcpServer::CompletionProvider {
 public:
  TestTemplateCompletionProvider()
      : CppMcpServer::CompletionProvider(makeParams()) {}

  CppMcp::CompletionResult complete(
      const std::string &principal_key, const std::string &argument_name,
      const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments) override {
    (void)principal_key;
    (void)argument_value;
    (void)context_arguments;
    CppMcp::CompletionResult result;
    if (argument_name == "name") {
      result.values = {"foo", "bar", "baz"};
    }
    return result;
  }

 private:
  static CppMcpServer::CompletionProvider::Params makeParams() {
    CppMcpServer::CompletionProvider::Params params;
    params.kind = CppMcp::CompletionRefKind::Resource;
    params.name = "test://templated/{name}";
    params.description = "Completions for templated_resource arguments";
    return params;
  }
};

}  // namespace

void registerTestCompletionProviders(CppMcpServer::MCPServer &server) {
  server.registerObject(std::make_shared<TestHelloCompletionProvider>());
  server.registerObject(std::make_shared<TestTemplateCompletionProvider>());
}
