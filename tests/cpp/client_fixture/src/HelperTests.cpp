// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "client/helper/ClientEventHelper.h"
#include "client/helper/CompletionEventHelper.h"
#include "client/helper/DiscoveryEventHelper.h"
#include "client/helper/InputRequestEventHelper.h"
#include "client/helper/NotificationEventHelper.h"
#include "client/helper/PromptsEventHelper.h"
#include "client/helper/ResourcesEventHelper.h"
#include "client/helper/TasksEventHelper.h"
#include "client/helper/ToolsEventHelper.h"
#include "common/MCPDefines.h"
#include "common/MRTR.h"
#include "common/helper/JsonHelper.h"

#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace CppMcpClient {
namespace {

bool check(bool condition, const std::string &message) {
  if (!condition) {
    std::cerr << "helper test failed: " << message << '\n';
  }
  return condition;
}

std::string jsonValue(const jsoncons::json &value) {
  return CppMcp::dumpCompact(value);
}

ClientEvent responseEvent(const std::string &method, jsoncons::json result) {
  if (!result.contains(CppMcp::kKeyResultType)) {
    result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  }
  ClientEvent event;
  event.type = ClientEventType::RequestCompleted;
  event.method = method;
  jsoncons::json response(jsoncons::json_object_arg);
  response[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  response[CppMcp::kKeyId] = "helper";
  response[CppMcp::kKeyResult] = std::move(result);
  event.data_jsonval = jsonValue(response);
  return event;
}

bool testCommonAndDiscovery() {
  jsoncons::json result(jsoncons::json_object_arg);
  result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  result["ttlMs"] = 250;
  result["cacheScope"] = "public";
  result["supportedVersions"] =
      jsoncons::json::array({CppMcp::kDefaultMcpProtocolVersion});
  result["instructions"] = "Use the helpers.";
  result["capabilities"]["tools"] = jsoncons::json::object();
  result["capabilities"]["extensions"]["com.example/test"] =
      jsoncons::json::object();
  result[CppMcp::kKeyMeta][CppMcp::kMetaServerInfo]["name"] = "helper-server";
  result[CppMcp::kKeyMeta][CppMcp::kMetaServerInfo]["version"] = "1.0";

  ClientEvent event = responseEvent(
      CppMcp::toString(CppMcp::MethodNames::ServerDiscover), result);
  event.type = ClientEventType::Discovery;

  bool ok = true;
  ok &= check(ClientEventHelper::isTerminal(event), "discovery terminal");
  ok &= check(ClientEventHelper::isSuccess(event), "discovery success");
  ok &= check(ClientEventHelper::resultJsonObj(event).has_value(),
              "discovery result");
  ok &=
      check(ClientEventHelper::resultType(event) == CppMcp::kResultTypeComplete,
            "resultType");
  ok &= check(ClientEventHelper::ttlMs(event) == 250, "ttlMs");
  ok &= check(ClientEventHelper::cacheScope(event) == "public", "cacheScope");
  jsoncons::json invalid_discovery = result;
  invalid_discovery["cacheScope"] = "shared";
  ClientEvent invalid =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::ServerDiscover),
                    std::move(invalid_discovery));
  invalid.type = ClientEventType::Discovery;
  ok &= check(!ClientEventHelper::cacheScope(invalid).has_value(),
              "invalid cacheScope");
  ok &= check(!DiscoveryEventHelper::result(invalid).has_value(),
              "malformed discovery rejected atomically");
  ok &= check(DiscoveryEventHelper::matches(event), "discovery matches");
  ok &= check(DiscoveryEventHelper::serverName(event) == "helper-server",
              "server name");
  ok &= check(DiscoveryEventHelper::serverVersion(event) == "1.0",
              "server version");
  ok &= check(DiscoveryEventHelper::supportedVersions(event) ==
                  std::vector<std::string>{CppMcp::kDefaultMcpProtocolVersion},
              "supported versions");
  ok &= check(DiscoveryEventHelper::instructions(event) == "Use the helpers.",
              "instructions");
  ok &= check(DiscoveryEventHelper::hasCapability(event, "tools"),
              "tools capability");
  ok &= check(DiscoveryEventHelper::hasExtension(event, "com.example/test"),
              "extension capability");

  ClientEvent failure;
  failure.type = ClientEventType::RequestFailed;
  failure.data_jsonval = std::string{
      R"({"jsonrpc":"2.0","id":"helper","error":{"code":-32602,"message":"invalid"}})"};
  ok &= check(ClientEventHelper::isFailure(failure), "failure classification");
  ok &= check(ClientEventHelper::errorCode(failure) == -32602, "error code");
  ok &= check(ClientEventHelper::errorMessage(failure) == "invalid",
              "error message");
  ClientEvent positive_failure;
  positive_failure.type = ClientEventType::RequestFailed;
  positive_failure.data_jsonval = std::string{
      R"({"jsonrpc":"2.0","id":"helper","error":{"code":7,"message":"extension"}})"};
  ok &= check(ClientEventHelper::errorCode(positive_failure) == 7,
              "positive extension error code");

  ClientEvent local;
  local.type = ClientEventType::TransportError;
  local.data_jsonval = R"({"message":"local"})";
  ok &= check(ClientEventHelper::errorMessage(local) == "local",
              "local error message");
  return ok;
}

bool testTools() {
  jsoncons::json list_result(jsoncons::json_object_arg);
  list_result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  list_result["ttlMs"] = 250;
  list_result["cacheScope"] = "public";
  list_result["tools"] = jsoncons::json::array();
  jsoncons::json first(jsoncons::json_object_arg);
  first["name"] = "alpha";
  first["inputSchema"]["type"] = "object";
  list_result["tools"].push_back(first);
  jsoncons::json second(jsoncons::json_object_arg);
  second["name"] = "beta";
  second["inputSchema"]["type"] = "object";
  list_result["tools"].push_back(second);
  ClientEvent list = responseEvent(
      CppMcp::toString(CppMcp::MethodNames::ToolsList), list_result);

  bool ok = true;
  ok &= check(ToolsEventHelper::isListResult(list), "tools list match");
  ok &= check(ToolsEventHelper::names(list) ==
                  std::vector<std::string>{"alpha", "beta"},
              "tool names");
  const std::optional<CppMcp::ToolDefinition> beta =
      ToolsEventHelper::find(list, "beta");
  ok &= check(beta.has_value() && beta->name == "beta", "find tool");

  jsoncons::json malformed_list = list_result;
  malformed_list["tools"][1]["name"] = 7;
  ClientEvent malformed =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::ToolsList),
                    std::move(malformed_list));
  ok &= check(!ToolsEventHelper::listResult(malformed).has_value(),
              "malformed tool list rejected atomically");
  ok &= check(ToolsEventHelper::names(malformed).empty(),
              "malformed tool list returns no partial names");

  jsoncons::json call_result(jsoncons::json_object_arg);
  call_result["isError"] = true;
  call_result["structuredContent"]["ok"] = false;
  call_result["content"] = jsoncons::json::array();
  jsoncons::json text(jsoncons::json_object_arg);
  text["type"] = "text";
  text["text"] = "failed";
  call_result["content"].push_back(text);
  jsoncons::json image(jsoncons::json_object_arg);
  image["type"] = "image";
  image["data"] = "AA==";
  image["mimeType"] = "image/png";
  call_result["content"].push_back(image);
  ClientEvent call = responseEvent(
      CppMcp::toString(CppMcp::MethodNames::ToolsCall), std::move(call_result));
  ok &= check(ToolsEventHelper::isCallResult(call), "tools call match");
  ok &= check(ToolsEventHelper::isToolError(call), "tool error");
  const std::optional<CppMcp::CallToolResult> parsed_call =
      ToolsEventHelper::callResult(call);
  ok &= check(parsed_call.has_value() &&
                  parsed_call->structuredContent_jsonval.has_value(),
              "structured content");
  ok &= check(parsed_call.has_value() &&
                  parsed_call->structuredContent_jsonval.has_value() &&
                  CppMcp::JsonHelper::booleanMember(
                      *parsed_call->structuredContent_jsonval, "ok") ==
                      std::optional<bool>(false),
              "shared JSON helper decodes Tool structured content");
  ok &= check(
      ToolsEventHelper::textContent(call) == std::vector<std::string>{"failed"},
      "tool text");
  ok &= check(ToolsEventHelper::names(call).empty(), "wrong shape empty");
  return ok;
}

bool testResourcesAndPrompts() {
  bool ok = true;
  jsoncons::json resources(jsoncons::json_object_arg);
  resources["ttlMs"] = 100;
  resources["cacheScope"] = "public";
  resources["resources"] = jsoncons::json::array();
  jsoncons::json resource(jsoncons::json_object_arg);
  resource["name"] = "Config";
  resource["uri"] = "file:///config";
  resources["resources"].push_back(resource);
  ClientEvent resource_list =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::ResourcesList),
                    std::move(resources));
  ok &= check(ResourcesEventHelper::uris(resource_list) ==
                  std::vector<std::string>{"file:///config"},
              "resource uris");
  ok &= check(ResourcesEventHelper::names(resource_list) ==
                  std::vector<std::string>{"Config"},
              "resource names");
  ok &= check(ResourcesEventHelper::findByUri(resource_list, "file:///config")
                  .has_value(),
              "find resource");

  jsoncons::json templates(jsoncons::json_object_arg);
  templates["ttlMs"] = 100;
  templates["cacheScope"] = "public";
  templates["resourceTemplates"] = jsoncons::json::array();
  jsoncons::json resource_template(jsoncons::json_object_arg);
  resource_template["uriTemplate"] = "note://{id}";
  resource_template["name"] = "note";
  templates["resourceTemplates"].push_back(resource_template);
  ClientEvent template_list = responseEvent(
      CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList),
      std::move(templates));
  ok &= check(ResourcesEventHelper::uriTemplates(template_list) ==
                  std::vector<std::string>{"note://{id}"},
              "resource templates");

  jsoncons::json read_result(jsoncons::json_object_arg);
  read_result["ttlMs"] = 100;
  read_result["cacheScope"] = "public";
  read_result["contents"] = jsoncons::json::array();
  jsoncons::json text_content(jsoncons::json_object_arg);
  text_content["uri"] = "file:///config";
  text_content["text"] = "hello";
  read_result["contents"].push_back(text_content);
  jsoncons::json blob_content(jsoncons::json_object_arg);
  blob_content["uri"] = "file:///blob";
  blob_content["blob"] = "AA==";
  read_result["contents"].push_back(blob_content);
  ClientEvent read =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::ResourcesRead),
                    std::move(read_result));
  ok &= check(ResourcesEventHelper::textContents(read) ==
                  std::vector<std::string>{"hello"},
              "text resource contents");
  ok &= check(ResourcesEventHelper::blobContents(read) ==
                  std::vector<std::string>{"AA=="},
              "blob resource contents");

  jsoncons::json prompt_list_result(jsoncons::json_object_arg);
  prompt_list_result["ttlMs"] = 100;
  prompt_list_result["cacheScope"] = "public";
  prompt_list_result["prompts"] = jsoncons::json::array();
  jsoncons::json prompt(jsoncons::json_object_arg);
  prompt["name"] = "summarize";
  prompt_list_result["prompts"].push_back(prompt);
  ClientEvent prompt_list =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::PromptsList),
                    std::move(prompt_list_result));
  ok &= check(PromptsEventHelper::names(prompt_list) ==
                  std::vector<std::string>{"summarize"},
              "prompt names");
  ok &= check(PromptsEventHelper::find(prompt_list, "summarize").has_value(),
              "find prompt");

  jsoncons::json prompt_result(jsoncons::json_object_arg);
  prompt_result["description"] = "description";
  prompt_result["messages"] = jsoncons::json::array();
  jsoncons::json message(jsoncons::json_object_arg);
  message["role"] = "user";
  message["content"]["type"] = "text";
  message["content"]["text"] = "Summarize.";
  prompt_result["messages"].push_back(message);
  ClientEvent prompt_event =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::PromptsGet),
                    std::move(prompt_result));
  ok &= check(PromptsEventHelper::description(prompt_event) == "description",
              "prompt description");
  ok &= check(PromptsEventHelper::textMessages(prompt_event) ==
                  std::vector<std::string>{"Summarize."},
              "prompt text");
  return ok;
}

bool testCompletionAndNotifications() {
  bool ok = true;
  jsoncons::json completion_result(jsoncons::json_object_arg);
  completion_result["completion"]["values"] =
      jsoncons::json::array({"alpha", "beta"});
  completion_result["completion"]["total"] = 3;
  completion_result["completion"]["hasMore"] = true;
  ClientEvent completion =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::CompletionComplete),
                    completion_result);
  ok &= check(CompletionEventHelper::values(completion) ==
                  std::vector<std::string>{"alpha", "beta"},
              "completion values");
  ok &=
      check(CompletionEventHelper::total(completion) == 3, "completion total");
  ok &= check(CompletionEventHelper::hasMore(completion), "completion hasMore");

  jsoncons::json unsigned_completion = completion_result;
  unsigned_completion["completion"]["total"] = static_cast<std::uint64_t>(3);
  ClientEvent unsigned_total =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::CompletionComplete),
                    std::move(unsigned_completion));
  ok &= check(CompletionEventHelper::total(unsigned_total) == 3,
              "unsigned completion total");

  jsoncons::json malformed_completion = completion_result;
  malformed_completion["completion"]["values"][1] = 7;
  ClientEvent malformed =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::CompletionComplete),
                    std::move(malformed_completion));
  ok &= check(!CompletionEventHelper::result(malformed).has_value(),
              "malformed completion rejected atomically");
  ok &= check(CompletionEventHelper::values(malformed).empty(),
              "malformed completion returns no partial values");

  ClientEvent progress;
  progress.type = ClientEventType::Progress;
  progress.data_jsonval = std::string{
      R"({"progressToken":"p","progress":2.0,"total":5.0,"message":"working"})"};
  ok &= check(NotificationEventHelper::isNotification(progress),
              "progress notification");
  ok &= check(NotificationEventHelper::progress(progress) == 2.0,
              "progress value");
  ok &=
      check(NotificationEventHelper::total(progress) == 5.0, "progress total");
  ok &= check(NotificationEventHelper::progressMessage(progress) == "working",
              "progress message");
  ok &= check(NotificationEventHelper::progressToken(progress).has_value(),
              "progress token");

  ClientEvent log;
  log.type = ClientEventType::LogMessage;
  log.data_jsonval =
      std::string{R"({"level":"info","logger":"helper","data":{"value":1}})"};
  ok &= check(NotificationEventHelper::logLevel(log) == "info", "log level");
  ok &= check(NotificationEventHelper::logger(log) == "helper", "logger");
  ok &= check(NotificationEventHelper::logDataJsonVal(log).has_value(),
              "log data");

  ClientEvent subscription;
  subscription.type = ClientEventType::SubscriptionStarted;
  jsoncons::json subscription_data(jsoncons::json_object_arg);
  subscription_data["notifications"]["toolsListChanged"] = true;
  subscription_data[CppMcp::kKeyMeta][CppMcp::kMetaSubscriptionId] = 42;
  subscription.data_jsonval = jsonValue(subscription_data);
  ok &= check(NotificationEventHelper::subscriptionId(subscription) == "42",
              "subscription id");
  ok &= check(NotificationEventHelper::acceptedFilter(subscription).has_value(),
              "accepted filter");

  ClientEvent updated;
  updated.type = ClientEventType::ResourceUpdated;
  updated.data_jsonval = R"({"uri":"file:///updated"})";
  ok &=
      check(NotificationEventHelper::resourceUri(updated) == "file:///updated",
            "resource updated uri");
  return ok;
}

bool testInputAndTasks() {
  bool ok = true;
  ClientEvent input;
  input.type = ClientEventType::CustomRequest;
  input.method = "com.example/input";
  input.inputHandle = 7;
  input.data_jsonval = std::string{
      R"({"key":"approval","request":{"method":"com.example/input","params":{"question":"Continue?"}},"requestState":"opaque"})"};
  ok &= check(InputRequestEventHelper::matches(input), "input matches");
  ok &= check(InputRequestEventHelper::isCustom(input), "custom input");
  ok &= check(InputRequestEventHelper::key(input) == "approval", "input key");
  ok &= check(InputRequestEventHelper::requestJsonObj(input).has_value(),
              "input request");
  ok &= check(InputRequestEventHelper::paramsJsonObj(input).has_value(),
              "input params");
  ok &= check(InputRequestEventHelper::requestState(input) == "opaque",
              "input state");

  jsoncons::json created_result(jsoncons::json_object_arg);
  created_result["resultType"] = "task";
  created_result["taskId"] = "task-1";
  created_result["status"] = "working";
  created_result["createdAt"] = "2026-08-07T12:00:00Z";
  created_result["lastUpdatedAt"] = "2026-08-07T12:00:00Z";
  created_result["ttlMs"] = jsoncons::null_type();
  created_result["pollIntervalMs"] = 100;
  ClientEvent created =
      responseEvent(CppMcp::toString(CppMcp::MethodNames::ToolsCall),
                    std::move(created_result));
  ok &= check(TasksEventHelper::isTaskCreated(created), "task created");
  ok &= check(TasksEventHelper::taskId(created) == "task-1", "created task id");
  ok &= check(TasksEventHelper::status(created) == "working", "task status");
  ok &=
      check(TasksEventHelper::pollIntervalMs(created) == 100, "poll interval");

  jsoncons::json task_result(jsoncons::json_object_arg);
  task_result["taskId"] = "task-1";
  task_result["status"] = "completed";
  task_result["statusMessage"] = "done";
  task_result["createdAt"] = "2026-08-07T12:00:00Z";
  task_result["lastUpdatedAt"] = "2026-08-07T12:01:00Z";
  task_result["ttlMs"] = jsoncons::null_type();
  task_result["result"]["content"] = jsoncons::json::array();
  ClientEvent polled = responseEvent(
      CppMcp::toString(CppMcp::MethodNames::TasksGet), std::move(task_result));
  ok &= check(TasksEventHelper::statusMessage(polled) == "done",
              "task status message");
  ok &= check(TasksEventHelper::taskResultJsonObj(polled).has_value(),
              "task result");

  ClientEvent update;
  update.type = ClientEventType::TaskUpdated;
  update.data_jsonval = std::string{
      R"({"taskId":"task-2","status":"input_required","createdAt":"2026-08-07T12:00:00Z","lastUpdatedAt":"2026-08-07T12:01:00Z","ttlMs":null,"inputRequests":{"q":{"method":"elicitation/create","params":{"mode":"form","message":"Continue?","requestedSchema":{"type":"object","properties":{}}}}}})"};
  ok &= check(TasksEventHelper::taskId(update) == "task-2", "updated task id");
  const std::map<std::string, CppMcp::InputRequest> input_requests =
      TasksEventHelper::inputRequests(update);
  const auto input_request = input_requests.find("q");
  ok &= check(input_request != input_requests.end() &&
                  std::holds_alternative<CppMcp::ElicitRequest>(
                      input_request->second.value),
              "typed task inputs");
  ok &= check(NotificationEventHelper::taskStatus(update) == "input_required",
              "notification task status");
  return ok;
}

bool testTypedMrtrValues() {
  bool ok = true;

  CppMcp::ToolUseContent tool_use;
  tool_use.id = "use-1";
  tool_use.name = "lookup";
  tool_use.input_jsonObj = R"({"query":"MCP"})";
  CppMcp::SamplingMessage user_message;
  user_message.role = CppMcp::MessageRole::User;
  user_message.contents.push_back(
      CppMcp::SamplingContent::makeText("Use a tool."));
  CppMcp::SamplingMessage assistant_message;
  assistant_message.role = CppMcp::MessageRole::Assistant;
  assistant_message.contents.push_back(CppMcp::SamplingContent{tool_use});
  CppMcp::ToolResultContent tool_result;
  tool_result.toolUseId = "use-1";
  tool_result.content.push_back(CppMcp::ContentBlock::makeText("Done."));
  CppMcp::SamplingMessage tool_result_message;
  tool_result_message.role = CppMcp::MessageRole::User;
  tool_result_message.contents.push_back(CppMcp::SamplingContent{tool_result});

  CppMcp::CreateMessageParams sampling_params;
  sampling_params.maxTokens = 64;
  sampling_params.messages = {user_message, assistant_message,
                              tool_result_message};
  const CppMcp::InputRequest sampling_request =
      CppMcp::makeSamplingInputRequest(sampling_params);
  const std::optional<jsoncons::json> sampling_json =
      CppMcp::inputRequestToJson(sampling_request);
  const std::optional<CppMcp::InputRequest> parsed_sampling =
      sampling_json.has_value()
          ? CppMcp::inputRequestFromJson(*sampling_json, false)
          : std::nullopt;
  ok &= check(parsed_sampling.has_value() &&
                  std::holds_alternative<CppMcp::CreateMessageRequest>(
                      parsed_sampling->value) &&
                  std::get<CppMcp::CreateMessageRequest>(parsed_sampling->value)
                          .params.messages.size() == 3,
              "typed sampling request round-trip");

  CppMcp::CreateMessageResult sampling_result;
  sampling_result.role = CppMcp::MessageRole::Assistant;
  sampling_result.contents.push_back(
      CppMcp::SamplingContent::makeText("Complete."));
  sampling_result.model = "helper-model";
  const CppMcp::InputResponse sampling_response{sampling_result};
  const std::optional<jsoncons::json> sampling_response_json =
      CppMcp::inputResponseToJson(sampling_response);
  ok &= check(sampling_response_json.has_value() &&
                  CppMcp::inputResponseFromJson(sampling_request,
                                                *sampling_response_json)
                      .has_value(),
              "typed sampling response round-trip");
  jsoncons::json missing_sampling_text = *sampling_response_json;
  missing_sampling_text["content"].erase("text");
  ok &= check(
      !CppMcp::inputResponseFromJson(sampling_request, missing_sampling_text)
           .has_value(),
      "sampling response with missing text rejected");

  CppMcp::ElicitRequest elicitation;
  elicitation.mode = CppMcp::ElicitationMode::Url;
  elicitation.message = "Complete sign-in.";
  elicitation.url = "https://example.invalid/authorize";
  const CppMcp::InputRequest elicitation_request{
      CppMcp::ElicitRequest(elicitation)};
  const std::optional<jsoncons::json> elicitation_json =
      CppMcp::inputRequestToJson(elicitation_request);
  ok &= check(
      elicitation_json.has_value() &&
          CppMcp::inputRequestFromJson(*elicitation_json, false).has_value(),
      "typed URL elicitation round-trip");
  CppMcp::InputRequiredResult url_required;
  url_required.inputRequests["url"] = elicitation_request;
  CppMcp::ClientCapabilities form_only;
  form_only.elicitation = CppMcp::ClientElicitationCapabilities();
  ok &= check(
      !CppMcp::inputRequiredResultToJson(url_required, form_only).has_value(),
      "URL elicitation rejected for Form-only client");
  CppMcp::ClientCapabilities url_only;
  url_only.elicitation = CppMcp::ClientElicitationCapabilities();
  url_only.elicitation->url_jsonObj = std::string("{}");
  ok &= check(
      CppMcp::inputRequiredResultToJson(url_required, url_only).has_value(),
      "URL elicitation accepted for URL-capable client");

  CppMcp::ElicitResult elicitation_result;
  elicitation_result.action = CppMcp::ElicitationAction::Accept;
  const CppMcp::InputResponse elicitation_response{elicitation_result};
  const std::optional<jsoncons::json> elicitation_response_json =
      CppMcp::inputResponseToJson(elicitation_response);
  ok &= check(elicitation_response_json.has_value() &&
                  CppMcp::inputResponseFromJson(elicitation_request,
                                                *elicitation_response_json)
                      .has_value(),
              "URL elicitation response without content accepted");
  jsoncons::json invalid_url_response = *elicitation_response_json;
  invalid_url_response["content"]["code"] = "secret";
  ok &= check(
      !CppMcp::inputResponseFromJson(elicitation_request, invalid_url_response)
           .has_value(),
      "URL elicitation response content rejected");

  CppMcp::ElicitRequest form_elicitation;
  form_elicitation.message = "Choose a value.";
  form_elicitation.requestedSchema_jsonObj = std::string{
      R"({"type":"object","properties":{"color":{"type":"string","enum":["red","blue"]}}})"};
  const CppMcp::InputRequest form_request{form_elicitation};
  const std::optional<jsoncons::json> form_json =
      CppMcp::inputRequestToJson(form_request);
  ok &= check(form_json.has_value() &&
                  CppMcp::inputRequestFromJson(*form_json, false).has_value(),
              "typed form elicitation round-trip");
  CppMcp::InputRequiredResult form_required;
  form_required.inputRequests["form"] = form_request;
  ok &= check(
      CppMcp::inputRequiredResultToJson(form_required, form_only).has_value(),
      "Form elicitation accepted for empty compatibility capability");
  ok &= check(
      !CppMcp::inputRequiredResultToJson(form_required, url_only).has_value(),
      "Form elicitation rejected for URL-only client");
  CppMcp::ElicitResult accepted_form;
  accepted_form.action = CppMcp::ElicitationAction::Accept;
  accepted_form.content = std::map<std::string, CppMcp::ElicitationValue>();
  (*accepted_form.content)["color"] = std::string("red");
  const std::optional<jsoncons::json> accepted_form_json =
      CppMcp::elicitResultToJson(accepted_form);
  ok &=
      check(accepted_form_json.has_value() &&
                CppMcp::inputResponseFromJson(form_request, *accepted_form_json)
                    .has_value(),
            "form elicitation response matches requested schema");
  (*accepted_form.content)["color"] = std::int64_t{7};
  const std::optional<jsoncons::json> invalid_form_response =
      CppMcp::elicitResultToJson(accepted_form);
  ok &= check(
      invalid_form_response.has_value() &&
          !CppMcp::inputResponseFromJson(form_request, *invalid_form_response)
               .has_value(),
      "form elicitation response schema mismatch rejected");

  CppMcp::ElicitRequest empty_form;
  empty_form.message = "Confirm.";
  empty_form.requestedSchema_jsonObj =
      std::string{R"({"type":"object","properties":{}})"};
  const CppMcp::InputRequest empty_form_request{empty_form};
  CppMcp::ElicitResult accepted_empty;
  accepted_empty.action = CppMcp::ElicitationAction::Accept;
  accepted_empty.content = std::map<std::string, CppMcp::ElicitationValue>();
  const std::optional<jsoncons::json> accepted_empty_json =
      CppMcp::elicitResultToJson(accepted_empty);
  ok &= check(accepted_empty_json.has_value() &&
                  accepted_empty_json->contains("content") &&
                  CppMcp::inputResponseFromJson(empty_form_request,
                                                *accepted_empty_json)
                      .has_value(),
              "accepted empty form preserves content object");
  CppMcp::ElicitResult missing_content;
  missing_content.action = CppMcp::ElicitationAction::Accept;
  const std::optional<jsoncons::json> missing_content_json =
      CppMcp::elicitResultToJson(missing_content);
  ok &= check(missing_content_json.has_value() &&
                  !CppMcp::inputResponseFromJson(empty_form_request,
                                                 *missing_content_json)
                       .has_value(),
              "accepted form response without content rejected");

  CppMcp::ListRootsResult roots_result;
  CppMcp::Root root;
  root.uri = "file:///workspace";
  root.name = "workspace";
  roots_result.roots.push_back(root);
  const CppMcp::InputRequest roots_request = CppMcp::makeRootsInputRequest();
  const CppMcp::InputResponse roots_response{roots_result};
  const std::optional<jsoncons::json> roots_json =
      CppMcp::inputResponseToJson(roots_response);
  ok &= check(
      roots_json.has_value() &&
          CppMcp::inputResponseFromJson(roots_request, *roots_json).has_value(),
      "typed roots response round-trip");

  jsoncons::json malformed = *sampling_json;
  malformed[CppMcp::kKeyParams]["maxTokens"] = "many";
  ok &= check(!CppMcp::inputRequestFromJson(malformed, false).has_value(),
              "invalid sampling maxTokens rejected");
  jsoncons::json empty_custom(jsoncons::json_object_arg);
  empty_custom[CppMcp::kKeyMethod] = "";
  empty_custom[CppMcp::kKeyParams] = jsoncons::json::object();
  ok &= check(!CppMcp::inputRequestFromJson(empty_custom).has_value(),
              "empty custom input method rejected");
  jsoncons::json wide_integer = *sampling_json;
  wide_integer[CppMcp::kKeyParams]["maxTokens"] =
      std::numeric_limits<std::int64_t>::max();
  ok &= check(CppMcp::inputRequestFromJson(wide_integer, false).has_value(),
              "signed 64-bit maxTokens accepted");
  jsoncons::json invalid_role = *sampling_json;
  invalid_role[CppMcp::kKeyParams]["messages"][1]["role"] = "user";
  ok &= check(!CppMcp::inputRequestFromJson(invalid_role, false).has_value(),
              "tool use in user message rejected");
  jsoncons::json mixed_tool_result = *sampling_json;
  mixed_tool_result[CppMcp::kKeyParams]["messages"][2]["content"] =
      jsoncons::json::array(
          {mixed_tool_result[CppMcp::kKeyParams]["messages"][2]["content"],
           jsoncons::json::parse(R"({"type":"text","text":"mixed"})")});
  ok &=
      check(!CppMcp::inputRequestFromJson(mixed_tool_result, false).has_value(),
            "mixed tool-result message rejected");
  jsoncons::json missing_tool_result = *sampling_json;
  missing_tool_result[CppMcp::kKeyParams]["messages"].erase(
      missing_tool_result[CppMcp::kKeyParams]["messages"]
          .array_range()
          .begin() +
      2);
  ok &= check(
      !CppMcp::inputRequestFromJson(missing_tool_result, false).has_value(),
      "unresolved tool use rejected");
  jsoncons::json reused_tool_id = *sampling_json;
  reused_tool_id[CppMcp::kKeyParams]["messages"].push_back(
      reused_tool_id[CppMcp::kKeyParams]["messages"][1]);
  reused_tool_id[CppMcp::kKeyParams]["messages"].push_back(
      reused_tool_id[CppMcp::kKeyParams]["messages"][2]);
  ok &= check(!CppMcp::inputRequestFromJson(reused_tool_id, false).has_value(),
              "reused sampling Tool-use id rejected");
  jsoncons::json empty_hint = *sampling_json;
  empty_hint[CppMcp::kKeyParams]["modelPreferences"]["hints"] =
      jsoncons::json::array({jsoncons::json::object()});
  ok &= check(CppMcp::inputRequestFromJson(empty_hint, false).has_value(),
              "model hint extension object accepted");
  jsoncons::json invalid_tools = *sampling_json;
  invalid_tools[CppMcp::kKeyParams]["tools"] = jsoncons::json::array(
      {jsoncons::json::parse(R"({"name":"lookup","inputSchema":{}})")});
  ok &= check(!CppMcp::inputRequestFromJson(invalid_tools, false).has_value(),
              "tool input schema without object type rejected");
  jsoncons::json valid_tools = *sampling_json;
  valid_tools[CppMcp::kKeyParams]["tools"] =
      jsoncons::json::array({jsoncons::json::parse(
          R"({"name":"lookup","inputSchema":{"type":"object"}})")});
  valid_tools[CppMcp::kKeyParams]["toolChoice"]["mode"] = "required";
  ok &= check(CppMcp::inputRequestFromJson(valid_tools, false).has_value(),
              "canonical sampling Tool definition accepted");
  valid_tools[CppMcp::kKeyParams]["toolChoice"]["mode"] = "sometimes";
  ok &= check(!CppMcp::inputRequestFromJson(valid_tools, false).has_value(),
              "unknown Tool choice mode rejected");
  jsoncons::json invalid_schema = *form_json;
  invalid_schema[CppMcp::kKeyParams]["requestedSchema"]["properties"]["color"]
                ["enum"] = jsoncons::json::array();
  invalid_schema[CppMcp::kKeyParams]["requestedSchema"]["properties"]["color"]
                ["enum"]
                    .push_back(7);
  ok &= check(!CppMcp::inputRequestFromJson(invalid_schema, false).has_value(),
              "malformed elicitation enum rejected");
  jsoncons::json invalid_url = *elicitation_json;
  invalid_url[CppMcp::kKeyParams]["url"] = "not a URI";
  ok &= check(!CppMcp::inputRequestFromJson(invalid_url, false).has_value(),
              "invalid URL elicitation URI rejected");
  jsoncons::json invalid_tool_result = *sampling_response_json;
  invalid_tool_result["content"] = jsoncons::json::parse(
      R"({"type":"tool_result","toolUseId":"use-1","content":[{}]})");
  ok &= check(
      !CppMcp::inputResponseFromJson(sampling_request, invalid_tool_result)
           .has_value(),
      "malformed sampling Tool result rejected");
  ok &= check(
      !CppMcp::inputResponseFromJson(roots_request, *sampling_response_json)
           .has_value(),
      "mismatched canonical response rejected");

  CppMcp::ClientCapabilities sampling_capabilities;
  sampling_capabilities.sampling = CppMcp::ClientSamplingCapabilities();
  CppMcp::InputRequiredResult malformed_required;
  CppMcp::CustomInputRequest reserved;
  reserved.method =
      CppMcp::toString(CppMcp::MethodNames::SamplingCreateMessage);
  reserved.params_jsonObj = R"({"maxTokens":"many","messages":[]})";
  malformed_required.inputRequests["bad"] =
      CppMcp::InputRequest{std::move(reserved)};
  ok &= check(!CppMcp::inputRequiredResultToJson(malformed_required,
                                                 sampling_capabilities)
                   .has_value(),
              "custom request cannot bypass canonical validation");

  CppMcp::ClientCapabilities extension_capabilities;
  CppMcp::InputRequiredResult custom_required;
  CppMcp::CustomInputRequest custom;
  custom.method = "com.example/confirm";
  custom.params_jsonObj = std::string("{}");
  custom_required.inputRequests["custom"] =
      CppMcp::InputRequest{std::move(custom)};
  const std::optional<jsoncons::json> custom_json =
      CppMcp::inputRequiredResultToJson(custom_required,
                                        extension_capabilities);
  ok &= check(custom_json.has_value() &&
                  custom_json->at(CppMcp::kKeyInputRequests).contains("custom"),
              "structurally valid custom input request preserved");
  return ok;
}

}  // namespace

bool runClientEventHelperTests() {
  return testCommonAndDiscovery() && testTools() && testResourcesAndPrompts() &&
         testCompletionAndNotifications() && testInputAndTasks() &&
         testTypedMrtrValues();
}

}  // namespace CppMcpClient
