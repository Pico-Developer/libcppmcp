// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"
#include "common/MCPTypes.h"

#include <iostream>
#include <map>
#include <string>
#include <variant>

namespace CppMcpClient {
namespace {

bool check(bool condition, const std::string &message) {
  if (!condition) {
    std::cerr << "type model test failed: " << message << '\n';
  }
  return condition;
}

bool testNeutralJsonAndIds() {
  bool ok = true;
  ok &= check(CppMcp::jsonValToJson("[1,true]").has_value(),
              "valid arbitrary JSON");
  ok &= check(!CppMcp::jsonValToJson(std::string{"{"}).has_value(),
              "malformed arbitrary JSON");
  ok &= check(CppMcp::jsonObjToJson(R"({"a":1})").has_value(),
              "valid JSON object");
  ok &= check(!CppMcp::jsonObjToJson("[]").has_value(),
              "array rejected as JSON object");

  CppMcp::RequestId string_id;
  string_id.value = std::string("request-1");
  const std::optional<CppMcp::RequestId> parsed_string_id =
      CppMcp::requestIdFromJson(CppMcp::requestIdToJson(string_id));
  ok &= check(parsed_string_id.has_value() &&
                  std::get<std::string>(parsed_string_id->value) == "request-1",
              "string request id round-trip");

  CppMcp::ProgressToken integer_token;
  integer_token.value = std::uint64_t{42};
  const std::optional<CppMcp::ProgressToken> parsed_token =
      CppMcp::progressTokenFromJson(CppMcp::progressTokenToJson(integer_token));
  ok &= check(parsed_token.has_value() &&
                  std::get<std::uint64_t>(parsed_token->value) == 42,
              "integer progress token round-trip");
  ok &= check(!CppMcp::requestIdFromJson(jsoncons::json(nullptr)).has_value(),
              "null request id rejected");
  return ok;
}

bool testImplementationAndCapabilities() {
  bool ok = true;
  CppMcp::Implementation implementation;
  implementation.name = "neutral-client";
  implementation.version = "1.0";
  implementation.title = "Neutral Client";
  implementation.websiteUrl = "https://example.test/client";
  implementation.icons.push_back(CppMcp::Icon{"https://example.test/icon.png",
                                              "image/png",
                                              {"48x48"},
                                              CppMcp::IconTheme::Light});
  const std::optional<jsoncons::json> implementation_json =
      CppMcp::implementationToJson(implementation);
  const std::optional<CppMcp::Implementation> parsed_implementation =
      implementation_json.has_value()
          ? CppMcp::implementationFromJson(*implementation_json)
          : std::nullopt;
  ok &= check(parsed_implementation.has_value() &&
                  parsed_implementation->icons.size() == 1 &&
                  parsed_implementation->title == "Neutral Client",
              "implementation round-trip");

  CppMcp::ClientCapabilities client;
  client.roots_jsonObj = std::string("{}");
  client.sampling = CppMcp::ClientSamplingCapabilities();
  client.sampling->tools_jsonObj = R"({"maxTools":4})";
  client.elicitation = CppMcp::ClientElicitationCapabilities();
  client.elicitation->form_jsonObj = std::string("{}");
  client.extensions_jsonObj[CppMcp::kExtensionTasks] = std::string("{}");
  client.experimental_jsonObj["preview"] = R"({"enabled":true})";
  client.additional_jsonval["future"] = "[1,2]";
  const std::optional<jsoncons::json> client_json =
      CppMcp::clientCapabilitiesToJson(client);
  const std::optional<CppMcp::ClientCapabilities> parsed_client =
      client_json.has_value() ? CppMcp::clientCapabilitiesFromJson(*client_json)
                              : std::nullopt;
  ok &=
      check(parsed_client.has_value() && parsed_client->supportsRoots() &&
                parsed_client->supportsSamplingTools() &&
                parsed_client->supportsElicitation() &&
                parsed_client->supportsFormElicitation() &&
                !parsed_client->supportsUrlElicitation() &&
                parsed_client->supportsTasks() && parsed_client->has("future"),
            "client capabilities round-trip");

  CppMcp::ClientCapabilities empty_elicitation;
  empty_elicitation.elicitation = CppMcp::ClientElicitationCapabilities();
  ok &= check(empty_elicitation.supportsFormElicitation() &&
                  !empty_elicitation.supportsUrlElicitation(),
              "empty elicitation capability means Form only");

  CppMcp::ClientCapabilities url_elicitation;
  url_elicitation.elicitation = CppMcp::ClientElicitationCapabilities();
  url_elicitation.elicitation->url_jsonObj = std::string("{}");
  ok &= check(!url_elicitation.supportsFormElicitation() &&
                  url_elicitation.supportsUrlElicitation(),
              "URL-only elicitation capability");

  CppMcp::ClientCapabilities mode_less_elicitation;
  mode_less_elicitation.elicitation = CppMcp::ClientElicitationCapabilities();
  mode_less_elicitation.elicitation->additional_jsonval["future"] = "true";
  ok &= check(
      !CppMcp::clientCapabilitiesToJson(mode_less_elicitation).has_value(),
      "elicitation capability without a supported mode rejected");

  CppMcp::ClientCapabilities invalid_client;
  invalid_client.extensions_jsonObj["tasks"] = std::string("{}");
  ok &= check(!CppMcp::clientCapabilitiesToJson(invalid_client).has_value(),
              "unprefixed extension rejected");

  CppMcp::ServerCapabilities server;
  server.completions_jsonObj = std::string("{}");
  server.prompts = CppMcp::ListChangedCapability{true, {}};
  server.resources =
      CppMcp::ResourceCapability{true, true, {{"future", {"7"}}}};
  server.tools = CppMcp::ListChangedCapability{false, {}};
  server.extensions_jsonObj[CppMcp::kExtensionTasks] = R"({"version":"1"})";
  const std::optional<jsoncons::json> server_json =
      CppMcp::serverCapabilitiesToJson(server);
  const std::optional<CppMcp::ServerCapabilities> parsed_server =
      server_json.has_value() ? CppMcp::serverCapabilitiesFromJson(*server_json)
                              : std::nullopt;
  ok &= check(
      parsed_server.has_value() && parsed_server->has("completions") &&
          parsed_server->has("resources") &&
          parsed_server->hasExtension(CppMcp::kExtensionTasks) &&
          parsed_server->resources->subscribe == true &&
          parsed_server->resources->additional_jsonval.at("future") == "7",
      "server capabilities round-trip");
  return ok;
}

bool testContentAndResults() {
  bool ok = true;
  CppMcp::Annotations annotations;
  annotations.audience = {CppMcp::MessageRole::User,
                          CppMcp::MessageRole::Assistant};
  annotations.priority = 0.75;

  CppMcp::ContentBlock text;
  text.value =
      CppMcp::TextContent{"hello", annotations, R"({"com.example/id":1})"};
  CppMcp::ContentBlock image;
  image.value =
      CppMcp::ImageContent{"AA==", "image/png", std::nullopt, std::nullopt};
  CppMcp::ContentBlock audio;
  audio.value =
      CppMcp::AudioContent{"AA==", "audio/wav", std::nullopt, std::nullopt};

  CppMcp::ResourceLink link;
  link.name = "guide";
  link.uri = "file:///guide.txt";
  link.annotations = annotations;
  CppMcp::ContentBlock resource_link;
  resource_link.value = link;

  CppMcp::TextResourceContents embedded_text;
  embedded_text.uri = "file:///embedded.txt";
  embedded_text.text = "embedded";
  CppMcp::ResourceContents embedded_contents;
  embedded_contents.value = embedded_text;
  CppMcp::EmbeddedResource embedded;
  embedded.resource = embedded_contents;
  CppMcp::ContentBlock embedded_block;
  embedded_block.value = embedded;

  for (const CppMcp::ContentBlock *block :
       {&text, &image, &audio, &resource_link, &embedded_block}) {
    const std::optional<jsoncons::json> serialized =
        CppMcp::contentBlockToJson(*block);
    ok &= check(serialized.has_value() &&
                    CppMcp::contentBlockFromJson(*serialized).has_value(),
                "content block round-trip");
  }

  CppMcp::CallToolResult tool_result;
  tool_result.content = {text, image, resource_link};
  tool_result.structuredContent_jsonval = R"({"answer":42,"items":[1,2]})";
  tool_result.meta_jsonObj = R"({"com.example/result":"tool"})";
  const std::optional<jsoncons::json> tool_json =
      CppMcp::callToolResultToJson(tool_result);
  const std::optional<CppMcp::CallToolResult> parsed_tool =
      tool_json.has_value() ? CppMcp::callToolResultFromJson(*tool_json)
                            : std::nullopt;
  ok &= check(parsed_tool.has_value() && parsed_tool->content.size() == 3 &&
                  *parsed_tool->structuredContent_jsonval ==
                      R"({"answer":42,"items":[1,2]})",
              "Tool result round-trip");

  CppMcp::InputContext input_context;
  CppMcp::RequestId request_id;
  request_id.value = std::string("request-1");
  input_context.requestId = request_id;
  input_context.progressToken = CppMcp::ProgressToken{{std::int64_t{7}}};
  input_context.inputResponses_jsonObj["answer"] = R"({"value":42})";
  ok &= check(input_context.findInputResponseJsonObj("answer") != nullptr &&
                  *input_context.findInputResponseJsonObj("answer") ==
                      R"({"value":42})",
              "neutral input context response lookup");

  const CppMcp::CallToolResult text_result =
      CppMcp::CallToolResult::makeText("done", R"({"done":true})");
  ok &= check(text_result.content.size() == 1 &&
                  text_result.structuredContent_jsonval.has_value(),
              "Tool text result factory");
  const CppMcp::ResourceContents text_contents =
      CppMcp::ResourceContents::makeText("file:///result.txt", "done",
                                         "text/plain");
  ok &= check(
      std::holds_alternative<CppMcp::TextResourceContents>(text_contents.value),
      "Resource text contents factory");

  CppMcp::GetPromptResult prompt_result;
  prompt_result.description = "Typed prompt";
  prompt_result.messages.push_back(
      CppMcp::PromptMessage{CppMcp::MessageRole::User, text});
  const std::optional<jsoncons::json> prompt_json =
      CppMcp::getPromptResultToJson(prompt_result);
  ok &= check(prompt_json.has_value() &&
                  CppMcp::getPromptResultFromJson(*prompt_json).has_value(),
              "Prompt result round-trip");

  CppMcp::BlobResourceContents blob;
  blob.uri = "file:///image.bin";
  blob.blob = "AA==";
  blob.mimeType = "application/octet-stream";
  CppMcp::ResourceContents blob_contents;
  blob_contents.value = blob;
  CppMcp::ReadResourceResult resource_result;
  resource_result.contents = {embedded_contents, blob_contents};
  resource_result.ttlMs = 500;
  resource_result.cacheScope = CppMcp::CacheScope::Public;
  const std::optional<jsoncons::json> resource_json =
      CppMcp::readResourceResultToJson(resource_result);
  const std::optional<CppMcp::ReadResourceResult> parsed_resource =
      resource_json.has_value()
          ? CppMcp::readResourceResultFromJson(*resource_json)
          : std::nullopt;
  ok &= check(parsed_resource.has_value() &&
                  parsed_resource->contents.size() == 2 &&
                  parsed_resource->ttlMs == 500 &&
                  parsed_resource->cacheScope == CppMcp::CacheScope::Public,
              "Resource result round-trip");

  CppMcp::CompletionResult completion_result;
  completion_result.values = {"Alice"};
  completion_result.total = 3;
  completion_result.hasMore = true;
  completion_result.meta_jsonObj = R"({"com.example/completion":"typed"})";
  const std::optional<jsoncons::json> completion_json =
      CppMcp::completionResultToJson(completion_result);
  ok &= check(completion_json.has_value() &&
                  completion_json->get_value_or<std::string>(
                      CppMcp::kKeyResultType, std::string()) ==
                      CppMcp::kResultTypeComplete &&
                  completion_json->at("completion").at("values").size() == 1 &&
                  completion_json->at(CppMcp::kKeyMeta)
                          .get_value_or<std::string>("com.example/completion",
                                                     std::string()) == "typed",
              "Completion result serialization");

  completion_result.total = 0;
  ok &= check(!CppMcp::completionResultToJson(completion_result).has_value(),
              "Completion total below returned value count rejected");
  completion_result.total = 3;
  completion_result.meta_jsonObj = R"({"invalid key":true})";
  ok &= check(!CppMcp::completionResultToJson(completion_result).has_value(),
              "Completion result invalid metadata rejected");

  CppMcp::ContentBlock invalid_image;
  invalid_image.value = CppMcp::ImageContent{"not-base64", "image/png",
                                             std::nullopt, std::nullopt};
  ok &= check(!CppMcp::contentBlockToJson(invalid_image).has_value(),
              "invalid image rejected");
  return ok;
}

std::map<std::string, jsoncons::json> makeSchemaInstances() {
  std::map<std::string, jsoncons::json> instances;

  CppMcp::Implementation implementation;
  implementation.name = "neutral-client";
  implementation.version = "1.0";
  implementation.title = "Neutral Client";
  implementation.websiteUrl = "https://example.test/client";
  implementation.icons.push_back(CppMcp::Icon{"https://example.test/icon.png",
                                              "image/png",
                                              {"48x48"},
                                              CppMcp::IconTheme::Light});
  instances["Implementation"] = *CppMcp::implementationToJson(implementation);

  CppMcp::ClientCapabilities client;
  client.roots_jsonObj = std::string("{}");
  client.sampling = CppMcp::ClientSamplingCapabilities();
  client.sampling->tools_jsonObj = std::string("{}");
  client.elicitation = CppMcp::ClientElicitationCapabilities();
  client.elicitation->form_jsonObj = std::string("{}");
  client.extensions_jsonObj[CppMcp::kExtensionTasks] = std::string("{}");
  instances["ClientCapabilities"] = *CppMcp::clientCapabilitiesToJson(client);

  CppMcp::ServerCapabilities server;
  server.completions_jsonObj = std::string("{}");
  server.prompts = CppMcp::ListChangedCapability{true, {}};
  server.resources = CppMcp::ResourceCapability{true, true, {}};
  server.tools = CppMcp::ListChangedCapability{true, {}};
  server.extensions_jsonObj[CppMcp::kExtensionTasks] = std::string("{}");
  instances["ServerCapabilities"] = *CppMcp::serverCapabilitiesToJson(server);

  CppMcp::ContentBlock text;
  text.value = CppMcp::TextContent{"hello", std::nullopt, std::nullopt};
  CppMcp::ContentBlock image;
  image.value =
      CppMcp::ImageContent{"AA==", "image/png", std::nullopt, std::nullopt};
  CppMcp::ContentBlock audio;
  audio.value =
      CppMcp::AudioContent{"AA==", "audio/wav", std::nullopt, std::nullopt};
  CppMcp::ResourceLink link;
  link.name = "guide";
  link.uri = "file:///guide.txt";
  CppMcp::ContentBlock resource_link;
  resource_link.value = link;
  CppMcp::TextResourceContents embedded_text;
  embedded_text.uri = "file:///embedded.txt";
  embedded_text.text = "embedded";
  CppMcp::ResourceContents embedded_contents;
  embedded_contents.value = embedded_text;
  CppMcp::EmbeddedResource embedded;
  embedded.resource = embedded_contents;
  CppMcp::ContentBlock embedded_block;
  embedded_block.value = embedded;

  instances["TextContent"] = *CppMcp::contentBlockToJson(text);
  instances["ImageContent"] = *CppMcp::contentBlockToJson(image);
  instances["AudioContent"] = *CppMcp::contentBlockToJson(audio);
  instances["ResourceLink"] = *CppMcp::contentBlockToJson(resource_link);
  instances["EmbeddedResource"] = *CppMcp::contentBlockToJson(embedded_block);

  CppMcp::CallToolResult tool_result;
  tool_result.content = {text, image, resource_link};
  tool_result.structuredContent_jsonval = R"({"answer":42})";
  instances["CallToolResult"] = *CppMcp::callToolResultToJson(tool_result);

  CppMcp::CompletionResult completion_result;
  completion_result.values = {"Alice"};
  completion_result.total = 1;
  completion_result.hasMore = false;
  completion_result.meta_jsonObj = R"({"com.example/completion":"typed"})";
  instances["CompleteResult"] =
      *CppMcp::completionResultToJson(completion_result);

  CppMcp::GetPromptResult prompt_result;
  prompt_result.description = "Typed prompt";
  prompt_result.messages.push_back(
      CppMcp::PromptMessage{CppMcp::MessageRole::User, text});
  instances["GetPromptResult"] = *CppMcp::getPromptResultToJson(prompt_result);

  CppMcp::BlobResourceContents blob;
  blob.uri = "file:///image.bin";
  blob.blob = "AA==";
  CppMcp::ResourceContents blob_contents;
  blob_contents.value = blob;
  CppMcp::ReadResourceResult resource_result;
  resource_result.contents = {embedded_contents, blob_contents};
  resource_result.ttlMs = 500;
  resource_result.cacheScope = CppMcp::CacheScope::Public;
  instances["ReadResourceResult"] =
      *CppMcp::readResourceResultToJson(resource_result);

  return instances;
}

}  // namespace

bool runTypeModelTests() {
  return testNeutralJsonAndIds() && testImplementationAndCapabilities() &&
         testContentAndResults();
}

jsoncons::json typedModelSchemaInstances() {
  jsoncons::json output(jsoncons::json_object_arg);
  for (const auto &entry : makeSchemaInstances()) {
    output[entry.first] = entry.second;
  }
  return output;
}

}  // namespace CppMcpClient
