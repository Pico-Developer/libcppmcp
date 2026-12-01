// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/MRTR.h"
#include "server/Rpc/Prompt.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceTemplate.h"
#include "server/Rpc/Tool.h"

#include "TestFixtures.h"
#include "TestSupport.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace {
// Tools
// ============================================================================

/// @brief Smallest possible tool: echoes its arguments and stream key.
///
/// Exercises the basic tools/call round-trip (tools.md) and confirms that the
/// per-request stream key is threaded through to tool execution. Uses an open
/// input schema (additionalProperties: true) so any arguments are accepted.
class TestEchoTool final : public CppMcpServer::Tool {
 public:
  TestEchoTool() : CppMcpServer::Tool(makeParams(std::nullopt)) {}

  explicit TestEchoTool(CppMcpServer::RateLimitRule rate_limit_rule)
      : CppMcpServer::Tool(makeParams(std::move(rate_limit_rule))) {}

 private:
  static CppMcpServer::Tool::Params makeParams(
      std::optional<CppMcpServer::RateLimitRule> rule) {
    CppMcpServer::Tool::Params params;
    params.name = "test_echo";
    params.description = "Echo arguments and stream key (test tool).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    schema["properties"] = jsoncons::json::object();
    schema["additionalProperties"] = true;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.rateLimitRule = std::move(rule);
    return params;
  }

 public:
  static CppMcpServer::RateLimitRule makeRateLimitRule() {
    CppMcpServer::RateLimitRule rule;
    rule.enabled = true;
    rule.capacity = 1;
    rule.refill_per_second = 0.0;
    rule.message = "Rate limit exceeded for tool test_echo";
    return rule;
  }

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["streamKey"] = ctx.streamKey;
    structured["arguments"] = parsed;
    return testToolOk(structured);
  }
};

/// @brief Tool with `x-mcp-header` annotations for SEP-2243 header mirroring.
class TestHeaderParamsTool final : public CppMcpServer::Tool {
 public:
  TestHeaderParamsTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["arguments"] = testParseJsonObject(arguments_jsonObj);
    return testToolOk(structured);
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_header_params";
    params.description =
        "Echo arguments that should be mirrored into Mcp-Param headers.";
    jsoncons::json schema(jsoncons::json_object_arg);
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["region"]["type"] = "string";
    props["region"]["x-mcp-header"] = "Region";
    props["count"]["type"] = "integer";
    props["count"]["x-mcp-header"] = "Count";
    props["enabled"]["type"] = "boolean";
    props["enabled"]["x-mcp-header"] = "Enabled";
    props["text"]["type"] = "string";
    props["text"]["x-mcp-header"] = "Text";
    props["nested"]["type"] = "object";
    props["nested"]["properties"]["label"]["type"] = "string";
    props["nested"]["properties"]["label"]["x-mcp-header"] = "Nested-Label";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    return params;
  }
};

/// @brief Tool that exercises the MRTR sampling flow.
///
/// First call returns an `input_required` result (mrtr.md) carrying a
/// `sampling/createMessage` input request under the key "q" plus an opaque
/// `requestState` that encodes the pending question. The client performs the
/// sampling and retries the same tools/call with the matching
/// `CreateMessageResult` in `inputResponses["q"]` and the echoed
/// `requestState`; this tool then returns the sampled text as a normal
/// (complete) result.
///
/// When the client did not declare the `sampling` capability the tool returns a
/// normal result explaining that sampling is unsupported, so it degrades
/// gracefully instead of requesting input the client cannot fulfill.
class TestSamplingTool final : public CppMcpServer::Tool {
 public:
  TestSamplingTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_sampling";
    params.description =
        "Request an LLM sample via the MRTR input flow (test tool).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["question"]["type"] = "string";
    schema["properties"] = props;
    schema["additionalProperties"] = true;
    params.inputSchema_jsonObj = testJsonObject(schema);
    // taskSupport=Optional so the same MRTR tool exercises both the synchronous
    // input flow and the task-augmented input flow.
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    // Retry phase: the client has returned the sampling result.
    if (const std::string *resp = ctx.findInputResponseJsonObj("q")) {
      const std::optional<CppMcp::CreateMessageResult> sampled =
          CppMcp::parseCreateMessageResult(*resp);
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = true;
      structured["requestState"] = ctx.requestState.value_or(std::string(""));
      if (sampled.has_value()) {
        structured["model"] = sampled->model;
        structured["sampledText"] =
            sampled->contents.empty()
                ? std::string()
                : sampled->contents.front().text().value_or(std::string());
      } else {
        structured["ok"] = false;
        structured["error"] = "malformed sampling result";
      }
      return testToolOk(structured);
    }

    // First phase: ask the client to sample.
    if (!ctx.clientCapabilities.supportsSampling()) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = false;
      structured["samplingSupported"] = false;
      return testToolOk(structured,
                        "Client does not support sampling; nothing to do.");
    }

    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    const std::string question = parsed.get_value_or<std::string>(
        "question", std::string("What is MCP?"));

    CppMcp::CreateMessageParams params;
    params.maxTokens = 100;
    params.systemPrompt = std::string("You are a helpful assistant.");
    CppMcp::SamplingMessage msg;
    msg.role = CppMcp::MessageRole::User;
    msg.contents.push_back(CppMcp::SamplingContent::makeText(question));
    params.messages.push_back(std::move(msg));

    // The fixture's continuation state is non-sensitive; it simply records the
    // question so the retry can be correlated for assertions.
    return CppMcp::requestSampling("q", params, std::string("q=") + question);
  }
};

/// @brief Tool that exercises MRTR elicitation/create input requests.
class TestElicitationTool final : public CppMcpServer::Tool {
 public:
  TestElicitationTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_elicitation";
    params.description = "Request user input via elicitation MRTR (test tool).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    schema["properties"] = jsoncons::json::object();
    schema["additionalProperties"] = true;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)arguments_jsonObj;
    if (const std::string *resp = ctx.findInputResponseJsonObj("e")) {
      const jsoncons::json parsed = testParseJsonObject(*resp);
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = true;
      structured["requestState"] = ctx.requestState.value_or(std::string(""));
      structured["elicitation"] = parsed;
      if (parsed.contains("content")) {
        structured["content"] = parsed.at("content");
      }
      return testToolOk(structured);
    }
    if (!ctx.clientCapabilities.supportsFormElicitation()) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = false;
      structured["elicitationSupported"] = false;
      return testToolOk(structured, "Client does not support elicitation.");
    }

    CppMcp::ElicitRequest request;
    request.message = "Provide a display name.";
    request.requestedSchema_jsonObj = std::string{
        R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})"};
    return CppMcp::requestElicitation("e", request, std::string("elicitation"));
  }
};

/// @brief Tool that exercises MRTR roots/list input requests.
class TestRootsTool final : public CppMcpServer::Tool {
 public:
  TestRootsTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_roots";
    params.description = "Request client roots via MRTR (test tool).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    schema["properties"] = jsoncons::json::object();
    schema["additionalProperties"] = true;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)arguments_jsonObj;
    if (const std::string *resp = ctx.findInputResponseJsonObj("r")) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = true;
      structured["requestState"] = ctx.requestState.value_or(std::string(""));
      structured["roots"] = testParseJsonObject(*resp);
      return testToolOk(structured);
    }
    if (!ctx.clientCapabilities.supportsRoots()) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = false;
      structured["rootsSupported"] = false;
      return testToolOk(structured, "Client does not support roots.");
    }
    return CppMcp::requestRoots("r", std::string("roots"));
  }
};

/// @brief Task-focused fixture that requests two client inputs in one round.
class TestMultiInputTool final : public CppMcpServer::Tool {
 public:
  TestMultiInputTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_multi_input";
    params.description = "Request sampling and roots in one task input round.";
    params.inputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{},"additionalProperties":false})"};
    params.taskSupport = CppMcp::TaskSupport::Required;
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)arguments_jsonObj;
    const std::string *sample = ctx.findInputResponseJsonObj("sample");
    const std::string *roots = ctx.findInputResponseJsonObj("roots");
    if (sample != nullptr && roots != nullptr) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["sample"] = testParseJsonObject(*sample);
      structured["roots"] = testParseJsonObject(*roots);
      return testToolOk(structured);
    }

    CppMcp::CreateMessageParams sampling;
    sampling.maxTokens = 20;
    CppMcp::SamplingMessage message;
    message.role = CppMcp::MessageRole::User;
    message.contents.push_back(CppMcp::SamplingContent::makeText("Say pong."));
    sampling.messages.push_back(std::move(message));

    CppMcp::InputRequiredResult required;
    required.inputRequests["sample"] =
        CppMcp::makeSamplingInputRequest(sampling);
    required.inputRequests["roots"] = CppMcp::makeRootsInputRequest();
    required.requestState = "multi-input";
    return required;
  }
};

/// @brief Requests application-defined MRTR input for client event coverage.
class TestCustomInputTool final : public CppMcpServer::Tool {
 public:
  TestCustomInputTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_custom_input";
    params.description = "Request extension-defined client input.";
    params.inputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{"invalid":{"type":"boolean"}},"additionalProperties":false})"};
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    if (const std::string *response = ctx.findInputResponseJsonObj("custom");
        response != nullptr) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["response"] = testParseJsonObject(*response);
      structured["requestState"] = ctx.requestState.value_or(std::string());
      return testToolOk(structured);
    }

    CppMcp::InputRequiredResult required;
    CppMcp::CustomInputRequest request;
    request.method = "com.example/confirm";
    if (testParseJsonObject(arguments_jsonObj)
            .get_value_or<bool>("invalid", false)) {
      request.params_jsonObj = "[]";
    } else {
      request.params_jsonObj = R"({"message":"Approve the custom operation?"})";
    }
    required.inputRequests["custom"] = CppMcp::InputRequest{std::move(request)};
    required.requestState = "custom-input";
    return required;
  }
};

/// @brief Emits a sequence of progress notifications for the active request.
///
/// Exercises progress.md: when the caller supplies a progressToken in the
/// request _meta, the receiver MAY stream notifications/progress updates keyed
/// by that token. The loop runs from 0..steps so callers observe a final
/// progress == total. Declares execution.taskSupport = "optional" (tasks.md) so
/// the same tool can also be invoked as a task.
class TestProgressTool final : public CppMcpServer::Tool {
 public:
  TestProgressTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_progress";
    params.description = "Emit progress notifications for the current request.";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["steps"]["type"] = "integer";
    props["delayMs"]["type"] = "integer";
    props["message"]["type"] = "string";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    const int steps = std::max(
        1, testGetInt(CppMcp::getMemberOr(parsed, "steps", nullptr), 5));
    const int delay_ms = std::max(
        0, testGetInt(CppMcp::getMemberOr(parsed, "delayMs", nullptr), 20));
    const std::string msg =
        parsed.get_value_or<std::string>("message", std::string(""));

    // Only emit progress when the caller opted in by providing a token
    // (progress.md: notifications are tied to a caller-supplied token).
    if (ctx.progressToken.has_value()) {
      for (int i = 0; i <= steps; ++i) {
        const double p = static_cast<double>(i);
        sendProgress(ctx, p, static_cast<double>(steps), msg);
        if (delay_ms > 0) {
          std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
      }
    }

    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["steps"] = steps;
    structured["delayMs"] = delay_ms;
    structured["progressTokenProvided"] = ctx.progressToken.has_value();
    return testToolOk(structured);
  }
};

/// @brief Sends a custom (non-standard) notification from within tool
/// execution.
///
/// Verifies that a Tool can push an arbitrary server->client notification via
/// the Tool base helper (basic.md notifications are one-way, no response).
/// The custom method `notifications/test/tool` lets the client suite assert
/// that tool-originated notifications reach the client transport.
class TestNotificationTool final : public CppMcpServer::Tool {
 public:
  TestNotificationTool() : CppMcpServer::Tool(makeParams()) {}

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_tool_send_notification";
    params.description =
        "Emit a custom notification through the Tool base helper.";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["tag"]["type"] = "string";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    return params;
  }

 public:
  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    jsoncons::json params(jsoncons::json_object_arg);
    params["surface"] = "tool";
    params["tag"] = parsed.get_value_or<std::string>("tag", std::string(""));
    const bool sent = sendNotification(ctx, "notifications/test/tool",
                                       testJsonObject(params));

    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["sent"] = sent;
    structured["tag"] = params["tag"];
    return testToolOk(structured);
  }
};

/// @brief Long-running tool that supports cooperative cancellation.
///
/// Exercises cancellation.md: the client issues notifications/cancelled for an
/// in-flight request id and the server stops work and MUST NOT emit a response
/// for the cancelled request. State is tracked per request id in an in-flight
/// map; cancel() flips an atomic flag the execute() loop polls. On cancel the
/// tool returns isError (tools.md), but the harness expects no JSON-RPC
/// response to actually be delivered for the cancelled call. Declares
/// execution.taskSupport = "optional" (tasks.md).
class TestCancellableSleepTool final : public CppMcpServer::Tool {
 public:
  TestCancellableSleepTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    const int total_ms = std::max(
        0, testGetInt(CppMcp::getMemberOr(parsed, "totalMs", nullptr), 2000));
    const int tick_ms = std::max(
        1, testGetInt(CppMcp::getMemberOr(parsed, "tickMs", nullptr), 50));
    const bool emit_progress = parsed.get_value_or<bool>("emitProgress", true);

    auto st = std::make_shared<State>();
    const std::string key = testInflightKey(ctx.streamKey, *ctx.requestId);
    {
      // Publish state so a concurrent cancel() can find this request.
      std::lock_guard<std::mutex> lock(mu_);
      inflight_[key] = st;
    }

    int elapsed = 0;
    // Sleep in small ticks so the cancelled flag is observed promptly.
    while (elapsed < total_ms && !st->cancelled.load()) {
      if (emit_progress && ctx.progressToken.has_value()) {
        sendProgress(ctx, static_cast<double>(elapsed),
                     static_cast<double>(total_ms), "sleeping");
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(tick_ms));
      elapsed += tick_ms;
    }

    {
      std::lock_guard<std::mutex> lock(mu_);
      inflight_.erase(key);
    }

    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = !st->cancelled.load();
    structured["cancelled"] = st->cancelled.load();
    structured["elapsedMs"] = elapsed;
    structured["totalMs"] = total_ms;
    structured["requestId"] = key;
    if (st->cancelled.load()) {
      return testToolError(structured, "cancelled");
    }
    return testToolOk(structured);
  }

  bool cancel(const std::string &stream_key,
              const CppMcp::RequestId &request_id) override {
    const std::string key = testInflightKey(stream_key, request_id);
    std::lock_guard<std::mutex> lock(mu_);
    auto it = inflight_.find(key);
    if (it != inflight_.end() && it->second) {
      it->second->cancelled.store(true);
      return true;
    }
    return false;
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_cancellable_sleep";
    params.description =
        "Sleep in small increments and support cooperative cancellation.";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["totalMs"]["type"] = "integer";
    props["tickMs"]["type"] = "integer";
    props["emitProgress"]["type"] = "boolean";
    schema["properties"] = props;
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

  struct State {
    std::atomic<bool> cancelled{false};
  };

  std::mutex mu_;
  std::map<std::string, std::shared_ptr<State>> inflight_;
};

/// @brief Triggers notifications/resources/updated for a caller-supplied URI.
///
/// Exercises resources.md subscriptions: the server delivers an updated
/// notification to clients subscribed to the URI. The injected callback
/// forwards to ResourcesHandler::notifyResourceUpdated, and the result reports
/// whether a subscriber was actually notified. Declares execution.taskSupport =
/// "optional" (tasks.md).
class TestNotifyResourceUpdatedTool final : public CppMcpServer::Tool {
 public:
  using NotifyResourceUpdated =
      std::function<bool(const std::string &, const std::string &)>;

  explicit TestNotifyResourceUpdatedTool(
      NotifyResourceUpdated notifyResourceUpdated)
      : CppMcpServer::Tool(makeParams()),
        notifyResourceUpdated_(std::move(notifyResourceUpdated)) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    const std::string uri =
        parsed.get_value_or<std::string>("uri", std::string(""));
    if (uri.empty()) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = false;
      structured["error"] = "missing uri";
      return testToolError(structured, "missing uri");
    }

    const bool notified = notifyResourceUpdated_
                              ? notifyResourceUpdated_(ctx.streamKey, uri)
                              : false;
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["uri"] = uri;
    structured["notified"] = notified;
    return testToolOk(structured);
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_notify_resource_updated";
    params.description =
        "Trigger notifications/resources/updated for a given URI "
        "(only if subscribed).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["uri"]["type"] = "string";
    schema["properties"] = props;
    schema["required"] = jsoncons::json::array();
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }

  NotifyResourceUpdated notifyResourceUpdated_;
};

/// @brief Advertises every optional Tool metadata field defined by the spec.
///
/// Data-type coverage fixture for tools.md: populates title, icons,
/// outputSchema, annotations (readOnlyHint/destructiveHint) and execution so
/// the client can assert these optional fields survive tools/list
/// serialization.
class TestToolMetadataTool final : public CppMcpServer::Tool {
 public:
  TestToolMetadataTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["ok"] = true;
    structured["arguments"] = testParseJsonObject(arguments_jsonObj);
    return testToolOk(structured);
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_tool_metadata";
    params.description =
        "Advertise optional Tool fields "
        "(title/icons/outputSchema/annotations/execution).";
    params.title = "Test Tool Metadata";

    // Required input schema.
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    schema["properties"] = jsoncons::json::object();
    schema["additionalProperties"] = true;
    params.inputSchema_jsonObj = testJsonObject(schema);

    // Optional output schema.
    jsoncons::json outputSchema = jsoncons::json::object();
    outputSchema["type"] = "object";
    outputSchema["properties"] = jsoncons::json::object();
    outputSchema["properties"]["ok"]["type"] = "boolean";
    outputSchema["additionalProperties"] = true;
    params.outputSchema_jsonObj = testJsonObject(outputSchema);

    // Optional icons array.
    params.icons.push_back(CppMcp::Icon{"https://example.invalid/icon.png",
                                        "image/png",
                                        {"48x48"},
                                        std::nullopt});

    // Optional annotations.
    CppMcp::ToolAnnotations annotations;
    annotations.title = "Test Tool Metadata";
    annotations.readOnlyHint = true;
    annotations.destructiveHint = false;
    annotations.idempotentHint = true;
    annotations.openWorldHint = false;
    params.annotations = std::move(annotations);

    // Optional execution settings (task support).
    params.taskSupport = CppMcp::TaskSupport::Optional;

    // Optional _meta extension metadata.
    params.meta_jsonObj = R"({"toolMetadata":true})";
    return params;
  }
};

/// @brief Exercises array-root outputSchema and array structuredContent.
class TestArrayOutputTool final : public CppMcpServer::Tool {
 public:
  TestArrayOutputTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    jsoncons::json users(jsoncons::json_array_arg);
    jsoncons::json first(jsoncons::json_object_arg);
    first["id"] = "1";
    first["name"] = "Ada";
    users.push_back(std::move(first));
    jsoncons::json second(jsoncons::json_object_arg);
    second["id"] = "2";
    second["name"] = "Grace";
    users.push_back(std::move(second));

    return CppMcp::CallToolResult::makeText(CppMcp::dumpCompact(users),
                                            CppMcp::dumpCompact(users));
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_array_output";
    params.description = "Return array-valued structuredContent.";
    params.inputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{},"additionalProperties":false})"};
    params.outputSchema_jsonObj = std::string{R"({
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {"type": "string"},
          "name": {"type": "string"}
        },
        "required": ["id", "name"]
      }
    })"};
    return params;
  }
};

/// @brief Returns structured content that violates its declared array schema.
class TestInvalidArrayOutputTool final : public CppMcpServer::Tool {
 public:
  TestInvalidArrayOutputTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    return CppMcp::CallToolResult::makeText("not-an-array",
                                            R"("not-an-array")");
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_invalid_array_output";
    params.description = "Return output that violates an array output schema.";
    params.inputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{},"additionalProperties":false})"};
    params.outputSchema_jsonObj =
        std::string{R"({"type":"array","items":{"type":"string"}})"};
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }
};

/// @brief Declares an outputSchema but returns no structuredContent.
///
/// A tool that advertises an outputSchema MUST emit conforming
/// structuredContent (tools.md, Output Schema). Omitting it entirely is a
/// server fault, so the server surfaces a protocol-level -32603.
class TestMissingStructuredOutputTool final : public CppMcpServer::Tool {
 public:
  TestMissingStructuredOutputTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    return CppMcp::CallToolResult::makeText("no structured content");
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_missing_structured_output";
    params.description = "Declare an outputSchema but omit structuredContent.";
    params.inputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{},"additionalProperties":false})"};
    params.outputSchema_jsonObj = std::string{
        R"({"type":"object","properties":{"ok":{"type":"boolean"}},)"
        R"("required":["ok"]})"};
    params.taskSupport = CppMcp::TaskSupport::Optional;
    return params;
  }
};

/// @brief Adds/removes tools, prompts, resources and templates at runtime.
///
/// Drives the list_changed flow across all four registries: each register/
/// unregister should cause the server to emit notifications/{tools,prompts,
/// resources}/list_changed (tools.md, prompts.md, resources.md) so the client
/// refreshes its caches. Also seeds an invalid root schema plus a valid schema
/// using an advanced JSON Schema 2020-12 keyword, proving the registry rejects
/// malformed schemas without rejecting standard vocabulary. Registry access is
/// brokered through injected callbacks.
class TestRegistryMutateTool final : public CppMcpServer::Tool {
 public:
  struct RegistryCallbacks {
    std::function<void(std::shared_ptr<CppMcpServer::Tool>)> registerTool;
    std::function<bool(const std::shared_ptr<CppMcpServer::Tool> &)>
        unregisterTool;
    std::function<void(std::shared_ptr<CppMcpServer::Prompt>)> registerPrompt;
    std::function<bool(const std::shared_ptr<CppMcpServer::Prompt> &)>
        unregisterPrompt;
    std::function<void(std::shared_ptr<CppMcpServer::Resource>)>
        registerResource;
    std::function<bool(const std::shared_ptr<CppMcpServer::Resource> &)>
        unregisterResource;
    std::function<void(std::shared_ptr<CppMcpServer::ResourceTemplate>)>
        registerResourceTemplate;
    std::function<bool(const std::shared_ptr<CppMcpServer::ResourceTemplate> &)>
        unregisterResourceTemplate;
  };

  explicit TestRegistryMutateTool(RegistryCallbacks callbacks)
      : CppMcpServer::Tool(makeParams()), callbacks_(std::move(callbacks)) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    const jsoncons::json parsed = testParseJsonObject(arguments_jsonObj);
    const std::string kind =
        parsed.get_value_or<std::string>("kind", std::string(""));
    const std::string op =
        parsed.get_value_or<std::string>("op", std::string(""));
    const std::string id =
        parsed.get_value_or<std::string>("id", std::string(""));
    if (kind.empty() || op.empty() || id.empty()) {
      jsoncons::json structured(jsoncons::json_object_arg);
      structured["ok"] = false;
      structured["error"] = "missing kind/op/id";
      return testToolError(structured, "missing kind/op/id");
    }

    jsoncons::json structured(jsoncons::json_object_arg);
    structured["kind"] = kind;
    structured["op"] = op;
    structured["id"] = id;

    if (op == "add") {
      if (kind == "tool") {
        const std::string name = "temp_tool_" + id;
        struct TempEchoTool final : public CppMcpServer::Tool {
          explicit TempEchoTool(std::string n)
              : CppMcpServer::Tool(makeParams(std::move(n))) {}
          static CppMcpServer::Tool::Params makeParams(std::string n) {
            CppMcpServer::Tool::Params params;
            params.name = std::move(n);
            params.description = "Temporary echo tool";
            jsoncons::json schema = jsoncons::json::object();
            schema["type"] = "object";
            schema["properties"] = jsoncons::json::object();
            schema["additionalProperties"] = true;
            params.inputSchema_jsonObj = testJsonObject(schema);
            return params;
          }
          std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
          execute(const CppMcp::InputContext &ctx,
                  const std::string &arguments_jsonObj) override {
            jsoncons::json structured(jsoncons::json_object_arg);
            structured["ok"] = true;
            structured["streamKey"] = ctx.streamKey;
            structured["arguments"] = testParseJsonObject(arguments_jsonObj);
            return testToolOk(structured);
          }
        };
        auto nt = std::make_shared<TempEchoTool>(name);
        callbacks_.registerTool(nt);
        {
          std::lock_guard<std::mutex> lock(mu_);
          temp_tools_[id] = nt;
        }
        structured["name"] = name;
        structured["ok"] = true;
        return testToolOk(structured);
      }

      if (kind == "invalid_tool_schema") {
        const std::string name = "temp_invalid_tool_schema_" + id;
        struct InvalidSchemaTool final : public CppMcpServer::Tool {
          explicit InvalidSchemaTool(std::string n)
              : CppMcpServer::Tool(makeParams(std::move(n))) {}
          static CppMcpServer::Tool::Params makeParams(std::string n) {
            CppMcpServer::Tool::Params params;
            params.name = std::move(n);
            params.description = "Invalid schema tool must be rejected";
            jsoncons::json schema = jsoncons::json::object();
            // Top-level inputSchema must be an "object" type; "array"
            // is invalid and construction is expected to be rejected.
            schema["type"] = "array";
            params.inputSchema_jsonObj = testJsonObject(schema);
            return params;
          }
          std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
          execute(const CppMcp::InputContext &ctx,
                  const std::string &arguments_jsonObj) override {
            (void)ctx;
            (void)arguments_jsonObj;
            jsoncons::json unexpected(jsoncons::json_object_arg);
            unexpected["unexpected"] = true;
            return testToolOk(unexpected);
          }
        };
        structured["name"] = name;
        try {
          callbacks_.registerTool(std::make_shared<InvalidSchemaTool>(name));
          structured["ok"] = false;
          structured["error"] = "invalid Tool construction unexpectedly passed";
        } catch (const std::invalid_argument &) {
          structured["ok"] = true;
          structured["rejectedAtConstruction"] = true;
        }
        return testToolOk(structured);
      }

      if (kind == "advanced_schema_tool") {
        const std::string name = "temp_advanced_schema_tool_" + id;
        struct AdvancedSchemaTool final : public CppMcpServer::Tool {
          explicit AdvancedSchemaTool(std::string n)
              : CppMcpServer::Tool(makeParams(std::move(n))) {}
          static CppMcpServer::Tool::Params makeParams(std::string n) {
            CppMcpServer::Tool::Params params;
            params.name = std::move(n);
            params.description = "Advanced JSON Schema 2020-12 keyword tool";
            jsoncons::json schema = jsoncons::json::object();
            schema["type"] = "object";
            // Exercise a full JSON Schema 2020-12 keyword.
            schema["dependentRequired"] = [] {
              jsoncons::json dep(jsoncons::json_object_arg);
              dep["a"] = jsoncons::json::array({"b"});
              return dep;
            }();
            params.inputSchema_jsonObj = testJsonObject(schema);
            return params;
          }
          std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
          execute(const CppMcp::InputContext &ctx,
                  const std::string &arguments_jsonObj) override {
            (void)ctx;
            (void)arguments_jsonObj;
            jsoncons::json unexpected(jsoncons::json_object_arg);
            unexpected["unexpected"] = true;
            return testToolOk(unexpected);
          }
        };
        callbacks_.registerTool(std::make_shared<AdvancedSchemaTool>(name));
        structured["name"] = name;
        structured["ok"] = true;
        return testToolOk(structured);
      }

      if (kind == "prompt") {
        const std::string name = "temp_prompt_" + id;
        struct TempPrompt final : public CppMcpServer::Prompt {
          explicit TempPrompt(std::string n)
              : CppMcpServer::Prompt(makeParams(std::move(n))) {}
          static CppMcpServer::Prompt::Params makeParams(std::string n) {
            CppMcpServer::Prompt::Params params;
            params.name = std::move(n);
            params.description = "Temporary prompt";
            params.arguments = {CppMcpServer::Prompt::PromptArgument{
                "name", "Name to greet", true}};
            return params;
          }
          std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
          get(const CppMcp::InputContext &ctx,
              const std::map<std::string, std::string> &arguments) override {
            (void)ctx;
            const auto found = arguments.find("name");
            const std::string who =
                found == arguments.end() ? std::string("world") : found->second;
            CppMcp::GetPromptResult result;
            result.description = "Temporary prompt";
            result.messages.push_back(CppMcp::PromptMessage{
                CppMcp::MessageRole::User,
                CppMcp::ContentBlock::makeText("Hello, " + who)});
            return result;
          }
        };
        auto p = std::make_shared<TempPrompt>(name);
        callbacks_.registerPrompt(p);
        {
          std::lock_guard<std::mutex> lock(mu_);
          temp_prompts_[id] = p;
        }
        structured["name"] = name;
        structured["ok"] = true;
        return testToolOk(structured);
      }

      if (kind == "resource") {
        const std::string uri = "test://temp/resource/" + id;
        struct TempResource final : public CppMcpServer::Resource {
          explicit TempResource(std::string u)
              : CppMcpServer::Resource(makeParams(std::move(u))) {}
          static CppMcpServer::Resource::Params makeParams(std::string u) {
            CppMcpServer::Resource::Params params;
            params.uri = std::move(u);
            params.name = "temp_resource";
            params.description = "Temporary resource";
            params.mimeType = "text/plain";
            return params;
          }
          std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
          read(const CppMcp::InputContext &ctx) override {
            sendProgress(ctx, 1.0, 1.0, "temp_resource");
            return testTextResourceResult(getUri(), "temporary", getMimeType());
          }
        };
        auto r = std::make_shared<TempResource>(uri);
        callbacks_.registerResource(r);
        {
          std::lock_guard<std::mutex> lock(mu_);
          temp_resources_[id] = r;
        }
        structured["uri"] = uri;
        structured["ok"] = true;
        return testToolOk(structured);
      }

      if (kind == "template") {
        const std::string tpl = "test://temp/template/" + id + "/{name}";
        struct TempTemplate final : public CppMcpServer::ResourceTemplate {
          explicit TempTemplate(std::string t)
              : CppMcpServer::ResourceTemplate(makeParams(std::move(t))) {}
          static CppMcpServer::ResourceTemplate::Params makeParams(
              std::string t) {
            CppMcpServer::ResourceTemplate::Params params;
            params.uriTemplate = std::move(t);
            params.name = "temp_template";
            params.description = "Temporary resource template";
            params.mimeType = "text/plain";
            return params;
          }
        };
        auto t = std::make_shared<TempTemplate>(tpl);
        callbacks_.registerResourceTemplate(t);
        {
          std::lock_guard<std::mutex> lock(mu_);
          temp_templates_[id] = t;
        }
        structured["uriTemplate"] = tpl;
        structured["ok"] = true;
        return testToolOk(structured);
      }

      structured["ok"] = false;
      structured["error"] = "unknown kind";
      return testToolError(structured, "unknown kind");
    }

    if (op == "remove") {
      if (kind == "tool") {
        std::shared_ptr<CppMcpServer::Tool> t;
        {
          std::lock_guard<std::mutex> lock(mu_);
          auto it = temp_tools_.find(id);
          if (it != temp_tools_.end()) {
            t = it->second;
            temp_tools_.erase(it);
          }
        }
        bool ok = false;
        if (t) {
          ok = callbacks_.unregisterTool(t);
        }
        structured["ok"] = ok;
        return testToolOk(structured);
      }
      if (kind == "prompt") {
        std::shared_ptr<CppMcpServer::Prompt> p;
        {
          std::lock_guard<std::mutex> lock(mu_);
          auto it = temp_prompts_.find(id);
          if (it != temp_prompts_.end()) {
            p = it->second;
            temp_prompts_.erase(it);
          }
        }
        bool ok = false;
        if (p) {
          ok = callbacks_.unregisterPrompt(p);
        }
        structured["ok"] = ok;
        return testToolOk(structured);
      }
      if (kind == "resource") {
        std::shared_ptr<CppMcpServer::Resource> r;
        {
          std::lock_guard<std::mutex> lock(mu_);
          auto it = temp_resources_.find(id);
          if (it != temp_resources_.end()) {
            r = it->second;
            temp_resources_.erase(it);
          }
        }
        bool ok = false;
        if (r) {
          ok = callbacks_.unregisterResource(r);
        }
        structured["ok"] = ok;
        return testToolOk(structured);
      }
      if (kind == "template") {
        std::shared_ptr<CppMcpServer::ResourceTemplate> t;
        {
          std::lock_guard<std::mutex> lock(mu_);
          auto it = temp_templates_.find(id);
          if (it != temp_templates_.end()) {
            t = it->second;
            temp_templates_.erase(it);
          }
        }
        bool ok = false;
        if (t) {
          ok = callbacks_.unregisterResourceTemplate(t);
        }
        structured["ok"] = ok;
        return testToolOk(structured);
      }
      structured["ok"] = false;
      structured["error"] = "unknown kind";
      return testToolError(structured, "unknown kind");
    }

    structured["ok"] = false;
    structured["error"] = "unknown op";
    return testToolError(structured, "unknown op");
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "test_registry_mutate";
    params.description =
        "Add/remove tools/resources/prompts/templates at runtime (test tool).";
    jsoncons::json schema = jsoncons::json::object();
    schema["type"] = "object";
    jsoncons::json props(jsoncons::json_object_arg);
    props["kind"]["type"] = "string";
    props["op"]["type"] = "string";
    props["id"]["type"] = "string";
    schema["properties"] = props;
    jsoncons::json req(jsoncons::json_array_arg);
    req.push_back("kind");
    req.push_back("op");
    req.push_back("id");
    schema["required"] = req;
    schema["additionalProperties"] = false;
    params.inputSchema_jsonObj = testJsonObject(schema);
    return params;
  }

  RegistryCallbacks callbacks_;
  std::mutex mu_;
  std::map<std::string, std::shared_ptr<CppMcpServer::Tool>> temp_tools_;
  std::map<std::string, std::shared_ptr<CppMcpServer::Prompt>> temp_prompts_;
  std::map<std::string, std::shared_ptr<CppMcpServer::Resource>>
      temp_resources_;
  std::map<std::string, std::shared_ptr<CppMcpServer::ResourceTemplate>>
      temp_templates_;
};

}  // namespace

void registerTestTools(CppMcpServer::MCPServer &server) {
  if (std::getenv("MCP_TEST_ENABLE_OBJECT_RATE_LIMIT")) {
    server.registerObject(
        std::make_shared<TestEchoTool>(TestEchoTool::makeRateLimitRule()));
  } else {
    server.registerObject(std::make_shared<TestEchoTool>());
  }
  server.registerObject(std::make_shared<TestHeaderParamsTool>());
  server.registerObject(std::make_shared<TestProgressTool>());
  server.registerObject(std::make_shared<TestSamplingTool>());
  server.registerObject(std::make_shared<TestElicitationTool>());
  server.registerObject(std::make_shared<TestRootsTool>());
  server.registerObject(std::make_shared<TestMultiInputTool>());
  server.registerObject(std::make_shared<TestCustomInputTool>());
  server.registerObject(std::make_shared<TestNotificationTool>());
  server.registerObject(std::make_shared<TestCancellableSleepTool>());
  server.registerObject(std::make_shared<TestNotifyResourceUpdatedTool>(
      [&server](const std::string &, const std::string &uri) {
        return server.notifyResourceUpdated(uri);
      }));
  server.registerObject(std::make_shared<TestToolMetadataTool>());
  server.registerObject(std::make_shared<TestArrayOutputTool>());
  server.registerObject(std::make_shared<TestInvalidArrayOutputTool>());
  server.registerObject(std::make_shared<TestMissingStructuredOutputTool>());
  server.registerObject(std::make_shared<TestRegistryMutateTool>(
      TestRegistryMutateTool::RegistryCallbacks{
          [&server](std::shared_ptr<CppMcpServer::Tool> object) {
            server.registerObject(std::move(object));
          },
          [&server](const std::shared_ptr<CppMcpServer::Tool> &object) {
            return server.unregisterObject(object);
          },
          [&server](std::shared_ptr<CppMcpServer::Prompt> object) {
            server.registerObject(std::move(object));
          },
          [&server](const std::shared_ptr<CppMcpServer::Prompt> &object) {
            return server.unregisterObject(object);
          },
          [&server](std::shared_ptr<CppMcpServer::Resource> object) {
            server.registerObject(std::move(object));
          },
          [&server](const std::shared_ptr<CppMcpServer::Resource> &object) {
            return server.unregisterObject(object);
          },
          [&server](std::shared_ptr<CppMcpServer::ResourceTemplate> object) {
            server.registerObject(std::move(object));
          },
          [&server](
              const std::shared_ptr<CppMcpServer::ResourceTemplate> &object) {
            return server.unregisterObject(object);
          },
      }));
}
