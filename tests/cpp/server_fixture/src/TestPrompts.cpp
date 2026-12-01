// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/MRTR.h"
#include "server/Rpc/Prompt.h"

#include "TestFixtures.h"
#include "TestSupport.h"

#include <memory>
#include <string>

namespace {
// Prompts
// ============================================================================

CppMcp::GetPromptResult promptResult(std::string description,
                                     std::string text) {
  CppMcp::GetPromptResult result;
  result.description = std::move(description);
  result.messages.push_back(
      CppMcp::PromptMessage{CppMcp::MessageRole::User,
                            CppMcp::ContentBlock::makeText(std::move(text))});
  return result;
}

/// @brief Prompt with a single required argument.
///
/// Backs prompts/get with argument substitution (prompts.md) and advertises the
/// optional prompt metadata fields (title, icons, annotations, _meta).
class TestHelloPrompt final : public CppMcpServer::Prompt {
 public:
  TestHelloPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)ctx;
    const auto found = arguments.find("name");
    const std::string who =
        found == arguments.end() ? std::string("world") : found->second;
    return promptResult(getDescription(), "Hello, " + who);
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_hello";
    params.description = "A simple prompt with a required argument.";
    params.title = "Hello Prompt";
    params.icons.push_back(
        CppMcp::Icon{"test://icons/prompt", "image/png", {}, std::nullopt});
    params.meta_jsonObj = R"({"promptMetadata":true})";
    params.arguments = {CppMcpServer::Prompt::PromptArgument{
        "name", "Name to greet", true, "Name"}};
    return params;
  }
};

/// @brief Prompt that drives the MRTR sampling flow.
///
/// Mirrors TestSamplingTool but for prompts/get: the first call returns an
/// input_required result with a sampling/createMessage request; the retry reads
/// the CreateMessageResult from inputResponses and embeds the sampled text in
/// the returned prompt messages.
class TestSamplingPrompt final : public CppMcpServer::Prompt {
 public:
  TestSamplingPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)arguments;
    if (const std::string *resp = ctx.findInputResponseJsonObj("q")) {
      const std::optional<CppMcp::CreateMessageResult> sampled =
          CppMcp::parseCreateMessageResult(*resp);
      const std::string text =
          sampled.has_value() && !sampled->contents.empty()
              ? sampled->contents.front().text().value_or(std::string())
              : std::string("(none)");
      return promptResult(getDescription(), "Sampled: " + text);
    }

    if (!ctx.clientCapabilities.supportsSampling()) {
      return promptResult(getDescription(), "sampling unsupported");
    }

    CppMcp::CreateMessageParams params;
    params.maxTokens = 64;
    CppMcp::SamplingMessage msg;
    msg.role = CppMcp::MessageRole::User;
    msg.contents.push_back(CppMcp::SamplingContent::makeText("Summarize MCP."));
    params.messages.push_back(std::move(msg));
    return CppMcp::requestSampling("q", params, std::string("prompt"));
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_sampling_prompt";
    params.description =
        "Resolve a prompt using an LLM sample via MRTR (test).";
    return params;
  }
};

/// @brief Prompt that requests user elicitation through MRTR.
class TestElicitationPrompt final : public CppMcpServer::Prompt {
 public:
  TestElicitationPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)arguments;
    if (const std::string *resp = ctx.findInputResponseJsonObj("e")) {
      return promptResult(getDescription(), "Elicited: " + *resp);
    }
    if (!ctx.clientCapabilities.supportsFormElicitation()) {
      return promptResult(getDescription(), "elicitation unsupported");
    }
    CppMcp::ElicitRequest request;
    request.message = "Provide prompt topic.";
    request.requestedSchema_jsonObj = std::string{
        R"({"type":"object","properties":{"topic":{"type":"string"}}})"};
    return CppMcp::requestElicitation("e", request,
                                      std::string("prompt-elicitation"));
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_elicitation_prompt";
    params.description = "Resolve a prompt using elicitation via MRTR (test).";
    return params;
  }
};

/// @brief Prompt that requests client roots through MRTR.
class TestRootsPrompt final : public CppMcpServer::Prompt {
 public:
  TestRootsPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)arguments;
    if (const std::string *resp = ctx.findInputResponseJsonObj("r")) {
      return promptResult(getDescription(), "Roots: " + *resp);
    }
    if (!ctx.clientCapabilities.supportsRoots()) {
      return promptResult(getDescription(), "roots unsupported");
    }
    return CppMcp::requestRoots("r", std::string("prompt-roots"));
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_roots_prompt";
    params.description = "Resolve a prompt using client roots via MRTR (test).";
    return params;
  }
};

/// @brief Prompt that takes no arguments.
///
/// Verifies prompts/get for a prompt with an empty argument list (prompts.md).
class TestNoArgsPrompt final : public CppMcpServer::Prompt {
 public:
  TestNoArgsPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)ctx;
    (void)arguments;
    return promptResult(getDescription(), "no-args");
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_no_args";
    params.description = "A prompt with no arguments.";
    return params;
  }
};

/// @brief Prompt whose get() emits a request progress notification.
///
/// Exercises progress.md from the prompts surface: prompts/get reports progress
/// keyed by the request's progressToken before returning its messages.
class TestProgressPrompt final : public CppMcpServer::Prompt {
 public:
  TestProgressPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    (void)arguments;
    sendProgress(ctx, 1.0, 1.0, "prompt");
    return promptResult(getDescription(), "prompt-progress");
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_prompt_progress";
    params.description = "A prompt that emits request progress.";
    return params;
  }
};

/// @brief Prompt whose get() emits a custom notification (optional argument).
///
/// Verifies a Prompt can push a server->client notification during prompts/get
/// (basic.md notifications) and reports whether it was sent. The "tag" argument
/// is optional (prompts.md optional arguments).
class TestNotificationPrompt final : public CppMcpServer::Prompt {
 public:
  TestNotificationPrompt() : CppMcpServer::Prompt(makeParams()) {}

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override {
    jsoncons::json params(jsoncons::json_object_arg);
    params["surface"] = "prompt";
    const auto tag = arguments.find("tag");
    params["tag"] = tag == arguments.end() ? std::string() : tag->second;
    const bool sent = sendNotification(ctx, "notifications/test/prompt",
                                       testJsonObject(params));

    CppMcp::GetPromptResult result =
        promptResult(getDescription(), "prompt-notification");
    result.meta_jsonObj = std::string{sent ? R"({"notificationSent":true})"
                                           : R"({"notificationSent":false})"};
    return result;
  }

 private:
  static CppMcpServer::Prompt::Params makeParams() {
    CppMcpServer::Prompt::Params params;
    params.name = "test_prompt_send_notification";
    params.description =
        "A prompt that emits a custom notification through the "
        "Prompt base helper.";
    CppMcpServer::Prompt::PromptArgument argument;
    argument.name = "tag";
    argument.description = "Notification tag";
    params.arguments = {std::move(argument)};
    return params;
  }
};

}  // namespace

void registerTestPrompts(CppMcpServer::MCPServer &server) {
  server.registerObject(std::make_shared<TestHelloPrompt>());
  server.registerObject(std::make_shared<TestNoArgsPrompt>());
  server.registerObject(std::make_shared<TestSamplingPrompt>());
  server.registerObject(std::make_shared<TestElicitationPrompt>());
  server.registerObject(std::make_shared<TestRootsPrompt>());
  server.registerObject(std::make_shared<TestProgressPrompt>());
  server.registerObject(std::make_shared<TestNotificationPrompt>());
}
