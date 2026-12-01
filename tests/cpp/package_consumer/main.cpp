// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/MCPClient.h"
#include "client/Transport/Transport.h"
#include "common/MCPTypes.h"
#include "common/helper/JsonHelper.h"
#include "server/MCPServer.h"
#include "server/Transport/Transport.h"
#include "server/helper/CompletionHelper.h"
#include "server/helper/InputContextHelper.h"
#include "server/helper/PromptHelper.h"
#include "server/helper/ResourceHelper.h"
#include "server/helper/ToolHelper.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

class PackageClientTransport final : public CppMcpClient::Transport {
 public:
  bool start() override { return true; }
  void stop() override {}

  SendResult sendMessage(std::string_view message_jsonObj) override {
    last_message_ = std::string(message_jsonObj);
    return SendResult::Accepted;
  }

  bool cancelRequest(const CppMcp::RequestId &request_id) override {
    cancelled_id_ = request_id;
    return true;
  }

  void updateToolDefinitions(
      const std::vector<CppMcp::ToolDefinition> &tools) override {
    tool_count_ = tools.size();
  }

 private:
  std::string last_message_;
  std::optional<CppMcp::RequestId> cancelled_id_;
  std::size_t tool_count_ = 0;
};

class PackageServerTransport final : public CppMcpServer::Transport {
 public:
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override {
    last_stream_key_ = std::string(stream_key);
    last_message_ = std::string(message_jsonObj);
    return true;
  }

  void start() override {}

 private:
  std::string last_stream_key_;
  std::string last_message_;
};

}  // namespace

bool serverHelperTutorialSnippetsCompile() {
  CppMcpServer::ToolHelper::Property title;
  title.name = "title";
  title.description = "Note title.";
  title.required = true;
  title.minLength = 1;
  const std::string schema =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({title});

  const std::string arguments{R"({"title":"Example","tags":[]})"};
  const std::optional<std::string> parsed_title =
      CppMcp::JsonHelper::stringMember(arguments, "title");
  const std::optional<std::vector<std::string>> tags =
      CppMcp::JsonHelper::stringArrayMember(arguments, "tags");

  const CppMcp::GetPromptResult prompt = CppMcpServer::PromptHelper::textResult(
      CppMcp::MessageRole::User, "Summarize the note.");
  const CppMcp::ReadResourceResult resource =
      CppMcpServer::ResourceHelper::textResult(
          "file:///example.txt", "Example", std::string("text/plain"),
          CppMcp::CacheScope::Private, 1000);
  const CppMcp::CompletionResult completion =
      CppMcpServer::CompletionHelper::prefixMatches(
          {"brief", "detailed", "bullets"}, "b");

  CppMcp::InputContext context;
  context.inputResponses_jsonObj["roots"] = R"({"roots":[]})";
  const std::optional<CppMcp::ListRootsResult> roots =
      CppMcpServer::InputContextHelper::rootsResponse(context, "roots");

  return schema.find("\"type\":\"object\"") != std::string::npos &&
         parsed_title == std::optional<std::string>("Example") &&
         tags.has_value() && tags->empty() && prompt.messages.size() == 1 &&
         resource.contents.size() == 1 &&
         completion.values == std::vector<std::string>({"brief", "bullets"}) &&
         roots.has_value();
}

int main() {
  auto client_transport = std::make_shared<PackageClientTransport>();
  CppMcpClient::ClientCreateInfo client_info;
  client_info.implementation.name = "package-consumer";
  client_info.implementation.version = "0.1.0";
  client_info.transportKind = CppMcp::TransportKind::Custom;
  client_info.customTransport = client_transport;
  CppMcpClient::MCPClient client(std::move(client_info));

  CppMcp::CompletionReference completion_reference;
  completion_reference.kind = CppMcp::CompletionRefKind::Prompt;
  completion_reference.value = "package_prompt";
  CppMcp::SubscriptionFilter subscription_filter;
  subscription_filter.toolsListChanged = true;

  auto server_transport = std::make_shared<PackageServerTransport>();
  CppMcpServer::ServerCreateInfo server_info;
  server_info.implementation.name = "package-consumer";
  server_info.implementation.version = "0.1.0";
  server_info.transportKind = CppMcp::TransportKind::Custom;
  server_info.customTransport = server_transport;
  CppMcpServer::MCPServer server(std::move(server_info));

  CppMcp::ClientCapabilities capabilities;
  capabilities.sampling = CppMcp::ClientSamplingCapabilities();
  capabilities.sampling->tools_jsonObj = std::string("{}");

  CppMcp::CallToolResult result;
  CppMcp::ContentBlock content;
  content.value =
      CppMcp::TextContent{"package ready", std::nullopt, std::nullopt};
  result.content.push_back(content);
  result.structuredContent_jsonval = R"({"ready":true})";

  CppMcp::InputContext context;
  context.inputResponses_jsonObj["answer"] = R"({"accepted":true})";
  CppMcp::InputRequiredResult required;
  CppMcp::CustomInputRequest approval;
  approval.method = "com.example/approve";
  approval.params_jsonObj = std::string("{}");
  required.inputRequests["approval"] =
      CppMcp::InputRequest{std::move(approval)};
  CppMcp::ReadResourceResult resource_result;
  resource_result.contents.push_back(CppMcp::ResourceContents::makeText(
      "file:///package.txt", "package ready", "text/plain"));
  CppMcpServer::ToolHelper::Property property;
  property.name = "value";
  property.type = CppMcpServer::ToolHelper::PropertyType::Integer;
  property.required = true;
  const std::string helper_schema =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({property});
  const std::optional<std::int64_t> helper_value =
      CppMcp::JsonHelper::signedIntegerMember(R"({"value":7})", "value");
  const CppMcp::GetPromptResult helper_prompt =
      CppMcpServer::PromptHelper::textResult(CppMcp::MessageRole::User,
                                             "package prompt");
  const CppMcp::ReadResourceResult helper_resource =
      CppMcpServer::ResourceHelper::textResult("file:///helper.txt", "helper");
  const CppMcp::CompletionResult helper_completion =
      CppMcpServer::CompletionHelper::prefixMatches({"alpha", "beta"}, "a");
  CppMcp::InputContext helper_context;
  helper_context.inputResponses_jsonObj["roots"] = R"({"roots":[]})";
  const std::optional<CppMcp::ListRootsResult> helper_roots =
      CppMcpServer::InputContextHelper::rootsResponse(helper_context, "roots");

  return server.getServerName() == std::string("package-consumer") &&
                 client.callTool("package_tool", R"({"value":1})") == 0 &&
                 client.complete(completion_reference, "value", "p") == 0 &&
                 client.listen(subscription_filter) == 0 &&
                 capabilities.supportsSamplingTools() &&
                 result.content.size() == 1 &&
                 context.findInputResponseJsonObj("answer") != nullptr &&
                 required.inputRequests.size() == 1 &&
                 resource_result.contents.size() == 1 &&
                 CppMcp::JsonHelper::stringMember(helper_schema, "type") ==
                     std::optional<std::string>("object") &&
                 helper_value == std::optional<std::int64_t>(7) &&
                 helper_prompt.messages.size() == 1 &&
                 helper_resource.contents.size() == 1 &&
                 helper_completion.values ==
                     std::vector<std::string>({"alpha"}) &&
                 helper_roots.has_value() &&
                 serverHelperTutorialSnippetsCompile()
             ? 0
             : 1;
}
