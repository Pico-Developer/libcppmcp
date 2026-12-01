// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "common/helper/JsonHelper.h"
#include "server/helper/CompletionHelper.h"
#include "server/helper/InputContextHelper.h"
#include "server/helper/PromptHelper.h"
#include "server/helper/ResourceHelper.h"
#include "server/helper/ToolHelper.h"

#include "TestFixtures.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

class CheckContext {
 public:
  void expect(bool condition, const std::string &message) {
    if (condition) {
      return;
    }
    passed_ = false;
    std::cerr << "server helper test failed: " << message << '\n';
  }

  bool passed() const { return passed_; }

 private:
  bool passed_ = true;
};

bool rejectsToolProperties(
    const std::vector<CppMcpServer::ToolHelper::Property> &properties) {
  try {
    (void)CppMcpServer::ToolHelper::objectSchemaJsonObj(properties);
    return false;
  } catch (const std::invalid_argument &) {
    return true;
  }
}

bool rejectsResourceText(const std::string &uri) {
  try {
    (void)CppMcpServer::ResourceHelper::textResult(uri, "text");
    return false;
  } catch (const std::invalid_argument &) {
    return true;
  }
}

bool rejectsResourceBlob(const std::string &uri, const std::string &blob) {
  try {
    (void)CppMcpServer::ResourceHelper::blobResult(uri, blob);
    return false;
  } catch (const std::invalid_argument &) {
    return true;
  }
}

void testJsonHelpers(CheckContext &checks) {
  const std::string object{R"({
    "name":"example",
    "signed":-7,
    "signedMax":9223372036854775807,
    "unsigned":8,
    "unsignedMax":18446744073709551615,
    "number":1.5,
    "enabled":true,
    "nested":{"value":1},
    "tags":["one","two"],
    "emptyTags":[],
    "wrongTags":["one",2],
    "fractional":7.5,
    "nullValue":null
  })"};

  checks.expect(CppMcp::JsonHelper::hasMember(object, "nullValue"),
                "hasMember must recognize JSON null");
  checks.expect(!CppMcp::JsonHelper::hasMember(object, "missing"),
                "hasMember must reject a missing member");
  checks.expect(CppMcp::JsonHelper::stringMember(object, "name") ==
                    std::optional<std::string>("example"),
                "stringMember must return a string");
  checks.expect(CppMcp::JsonHelper::signedIntegerMember(object, "signed") ==
                    std::optional<std::int64_t>(-7),
                "signedIntegerMember must return negative values");
  checks.expect(
      CppMcp::JsonHelper::signedIntegerMember(object, "signedMax") ==
          std::optional<std::int64_t>(std::numeric_limits<std::int64_t>::max()),
      "signedIntegerMember must preserve INT64_MAX");
  checks.expect(!CppMcp::JsonHelper::signedIntegerMember(object, "unsignedMax")
                     .has_value(),
                "signedIntegerMember must reject values above INT64_MAX");
  checks.expect(CppMcp::JsonHelper::unsignedIntegerMember(object, "unsigned") ==
                    std::optional<std::uint64_t>(8),
                "unsignedIntegerMember must return nonnegative values");
  checks.expect(
      CppMcp::JsonHelper::unsignedIntegerMember(object, "unsignedMax") ==
          std::optional<std::uint64_t>(
              std::numeric_limits<std::uint64_t>::max()),
      "unsignedIntegerMember must preserve UINT64_MAX");
  checks.expect(
      !CppMcp::JsonHelper::unsignedIntegerMember(object, "signed").has_value(),
      "unsignedIntegerMember must reject negative values");
  checks.expect(
      !CppMcp::JsonHelper::signedIntegerMember(object, "fractional")
              .has_value() &&
          !CppMcp::JsonHelper::unsignedIntegerMember(object, "fractional")
               .has_value(),
      "integer helpers must reject fractional numbers");
  checks.expect(CppMcp::JsonHelper::numberMember(object, "number") ==
                    std::optional<double>(1.5),
                "numberMember must return finite numbers");
  checks.expect(CppMcp::JsonHelper::booleanMember(object, "enabled") ==
                    std::optional<bool>(true),
                "booleanMember must return booleans");

  const std::optional<std::string> nested =
      CppMcp::JsonHelper::objectMemberJsonObj(object, "nested");
  checks.expect(nested.has_value() && *nested == R"({"value":1})",
                "objectMember must return an owned nested object");
  checks.expect(
      CppMcp::JsonHelper::memberJsonVal(object, "nullValue").value_or("null") ==
          "null",
      "member must preserve JSON null");
  checks.expect(CppMcp::JsonHelper::stringArrayMember(object, "tags") ==
                    std::optional<std::vector<std::string>>({"one", "two"}),
                "stringArrayMember must preserve strings in order");

  const std::optional<std::vector<std::string>> empty =
      CppMcp::JsonHelper::stringArrayMember(object, "emptyTags");
  checks.expect(empty.has_value() && empty->empty(),
                "stringArrayMember must preserve a valid empty array");
  checks.expect(
      !CppMcp::JsonHelper::stringArrayMember(object, "wrongTags").has_value(),
      "stringArrayMember must reject mixed arrays");
  checks.expect(
      !CppMcp::JsonHelper::stringArrayMember(object, "missing").has_value(),
      "stringArrayMember must distinguish a missing member");
  checks.expect(
      !CppMcp::JsonHelper::stringArrayMember(R"({"tags":"wrong"})", "tags")
           .has_value(),
      "stringArrayMember must reject non-array values");
  checks.expect(
      !CppMcp::JsonHelper::stringMember(std::string{"{"}, "name").has_value(),
      "JSON helpers must reject malformed input");
  checks.expect(!CppMcp::JsonHelper::hasMember("[]", "name"),
                "JSON helpers must reject a non-object root");
}

void testToolHelpers(CheckContext &checks) {
  CppMcpServer::ToolHelper::Property name;
  name.name = "name";
  name.description = "Display name";
  name.required = true;
  name.minLength = 1;
  name.maxLength = 20;

  CppMcpServer::ToolHelper::Property count;
  count.name = "count";
  count.type = CppMcpServer::ToolHelper::PropertyType::Integer;
  count.minimum = 1;
  count.maximum = 10;

  CppMcpServer::ToolHelper::Property style;
  style.name = "style";
  style.enumValues = {"brief", "detailed"};

  CppMcpServer::ToolHelper::Property enabled;
  enabled.name = "enabled";
  enabled.type = CppMcpServer::ToolHelper::PropertyType::Boolean;
  enabled.required = true;

  CppMcpServer::ToolHelper::Property ratio;
  ratio.name = "ratio";
  ratio.type = CppMcpServer::ToolHelper::PropertyType::Number;

  CppMcpServer::ToolHelper::Property metadata;
  metadata.name = "metadata";
  metadata.type = CppMcpServer::ToolHelper::PropertyType::Object;

  CppMcpServer::ToolHelper::Property values;
  values.name = "values";
  values.type = CppMcpServer::ToolHelper::PropertyType::Array;

  const std::string schema = CppMcpServer::ToolHelper::objectSchemaJsonObj(
      {name, count, style, enabled, ratio, metadata, values});
  const std::string empty_schema =
      CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
  const jsoncons::json parsed = jsoncons::json::parse(schema);
  const jsoncons::json properties = parsed["properties"];
  checks.expect(
      parsed["type"] == "object" && parsed["additionalProperties"] == false,
      "objectSchema must emit a closed object by default");
  checks.expect(properties["name"]["type"] == "string" &&
                    properties["count"]["type"] == "integer" &&
                    properties["ratio"]["type"] == "number" &&
                    properties["enabled"]["type"] == "boolean" &&
                    properties["metadata"]["type"] == "object" &&
                    properties["values"]["type"] == "array",
                "objectSchema must emit every supported property type");
  checks.expect(properties["name"]["description"] == "Display name" &&
                    properties["name"]["minLength"] == 1 &&
                    properties["name"]["maxLength"] == 20,
                "objectSchema must emit string constraints");
  checks.expect(properties["count"]["minimum"] == 1.0 &&
                    properties["count"]["maximum"] == 10.0,
                "objectSchema must emit numeric constraints");
  checks.expect(properties["style"]["enum"].size() == 2,
                "objectSchema must emit string enum values");
  checks.expect(parsed["required"].size() == 2 &&
                    parsed["required"][0] == "name" &&
                    parsed["required"][1] == "enabled",
                "objectSchema must preserve required-property order");

  const jsoncons::json parsed_open = jsoncons::json::parse(
      CppMcpServer::ToolHelper::objectSchemaJsonObj({name}, true));
  checks.expect(parsed_open["additionalProperties"] == true,
                "objectSchema must support additional properties");
  const jsoncons::json parsed_empty = jsoncons::json::parse(empty_schema);
  checks.expect(parsed_empty["type"] == "object" &&
                    parsed_empty["properties"].empty() &&
                    parsed_empty["additionalProperties"] == false,
                "emptyObjectSchema must emit a closed no-argument schema");

  checks.expect(rejectsToolProperties({name, name}),
                "objectSchema must reject duplicate property names");
  CppMcpServer::ToolHelper::Property empty_name;
  checks.expect(rejectsToolProperties({empty_name}),
                "objectSchema must reject an empty property name");

  CppMcpServer::ToolHelper::Property invalid = count;
  invalid.minLength = 1;
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject string bounds on integers");
  invalid = name;
  invalid.minimum = 1;
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject numeric bounds on strings");
  invalid = enabled;
  invalid.enumValues = {"true"};
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject string enums on booleans");
  invalid = style;
  invalid.enumValues = {"brief", "brief"};
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject duplicate enum values");
  invalid = count;
  invalid.minimum = 10;
  invalid.maximum = 1;
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject reversed numeric bounds");
  invalid = name;
  invalid.minLength = 20;
  invalid.maxLength = 1;
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject reversed string lengths");
  invalid = ratio;
  invalid.minimum = std::numeric_limits<double>::infinity();
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject infinite minimum values");
  invalid.minimum = std::nullopt;
  invalid.maximum = std::numeric_limits<double>::quiet_NaN();
  checks.expect(rejectsToolProperties({invalid}),
                "objectSchema must reject NaN maximum values");
}

void testInputContextHelpers(CheckContext &checks) {
  CppMcp::InputContext context;
  context.inputResponses_jsonObj["sample"] = std::string{
      R"({"role":"assistant","content":[{"type":"text","text":"hello"}],"model":"fixture"})"};
  context.inputResponses_jsonObj["roots"] = std::string{
      R"({"roots":[{"uri":"file:///workspace","name":"workspace"}]})"};
  context.inputResponses_jsonObj["elicit"] =
      std::string{R"({"action":"accept","content":{"name":"Ada"}})"};
  context.inputResponses_jsonObj["custom"] = R"({"com.example/value":7})";
  context.inputResponses_jsonObj["malformed"] = std::string{"{"};

  CppMcp::ElicitRequest request;
  request.mode = CppMcp::ElicitationMode::Form;
  request.message = "Name";
  request.requestedSchema_jsonObj = std::string{
      R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})"};

  const std::optional<CppMcp::CreateMessageResult> sampling =
      CppMcpServer::InputContextHelper::samplingResponse(context, "sample");
  checks.expect(sampling.has_value() && sampling->model == "fixture",
                "samplingResponse must parse a valid response");
  const std::optional<CppMcp::ListRootsResult> roots =
      CppMcpServer::InputContextHelper::rootsResponse(context, "roots");
  checks.expect(roots.has_value() && roots->roots.size() == 1,
                "rootsResponse must parse a valid response");
  const std::optional<CppMcp::ElicitResult> elicitation =
      CppMcpServer::InputContextHelper::elicitationResponse(context, "elicit",
                                                            request);
  checks.expect(elicitation.has_value() &&
                    elicitation->action == CppMcp::ElicitationAction::Accept,
                "elicitationResponse must parse a valid response");
  checks.expect(
      CppMcpServer::InputContextHelper::responseJsonObj(context, "custom")
              .value_or("{}") == R"({"com.example/value":7})",
      "response must return an owned extension response");
  checks.expect(
      !CppMcpServer::InputContextHelper::responseJsonObj(context, "missing")
           .has_value(),
      "response must reject a missing key");
  checks.expect(
      !CppMcpServer::InputContextHelper::samplingResponse(context, "roots")
           .has_value(),
      "samplingResponse must reject the wrong response type");
  checks.expect(
      !CppMcpServer::InputContextHelper::samplingResponse(context, "malformed")
              .has_value() &&
          !CppMcpServer::InputContextHelper::elicitationResponse(
               context, "malformed", request)
               .has_value() &&
          !CppMcpServer::InputContextHelper::rootsResponse(context, "malformed")
               .has_value(),
      "typed InputContext helpers must reject malformed responses");
}

CppMcp::GetPromptResult makePromptHelperResult() {
  return CppMcpServer::PromptHelper::textResult(
      CppMcp::MessageRole::User, "hello", std::string("description"));
}

CppMcp::ReadResourceResult makeResourceHelperResult() {
  return CppMcpServer::ResourceHelper::textResult(
      "file:///text", "hello", std::string("text/plain"),
      CppMcp::CacheScope::Public, 500);
}

CppMcp::CompletionResult makeCompletionHelperResult() {
  return CppMcpServer::CompletionHelper::prefixMatches(
      {"brief", "bullets", "detailed", "broad"}, "b", 2);
}

void testResultHelpers(CheckContext &checks) {
  const CppMcp::GetPromptResult prompt = makePromptHelperResult();
  checks.expect(prompt.description == std::optional<std::string>("description"),
                "PromptHelper must preserve the description");
  checks.expect(
      prompt.messages.size() == 1 &&
          std::get<CppMcp::TextContent>(prompt.messages.front().content.value)
                  .text == "hello",
      "PromptHelper must build one text message");
  const std::optional<jsoncons::json> prompt_json =
      CppMcp::getPromptResultToJson(prompt);
  checks.expect(
      prompt_json.has_value() &&
          CppMcp::getPromptResultFromJson(*prompt_json).has_value(),
      "PromptHelper output must round-trip through production adapters");

  const CppMcp::ReadResourceResult text = makeResourceHelperResult();
  checks.expect(text.contents.size() == 1 && text.ttlMs == 500 &&
                    text.cacheScope == CppMcp::CacheScope::Public,
                "ResourceHelper must preserve cache hints");
  checks.expect(
      std::get<CppMcp::TextResourceContents>(text.contents.front().value)
              .text == "hello",
      "ResourceHelper must build text contents");
  const CppMcp::ReadResourceResult immediate =
      CppMcpServer::ResourceHelper::textResult("file:///immediate", "");
  checks.expect(immediate.ttlMs == 0 &&
                    immediate.cacheScope == CppMcp::CacheScope::Private,
                "ResourceHelper zero TTL must mean immediately stale");
  const CppMcp::ReadResourceResult blob =
      CppMcpServer::ResourceHelper::blobResult(
          "file:///blob", "aGVsbG8=", std::string("application/octet-stream"));
  checks.expect(
      std::get<CppMcp::BlobResourceContents>(blob.contents.front().value)
              .blob == "aGVsbG8=",
      "ResourceHelper must preserve canonical Base64");
  const CppMcp::ReadResourceResult empty_blob =
      CppMcpServer::ResourceHelper::blobResult("file:///empty", "");
  checks.expect(
      std::get<CppMcp::BlobResourceContents>(empty_blob.contents.front().value)
          .blob.empty(),
      "ResourceHelper must accept empty canonical Base64");
  checks.expect(rejectsResourceText("not a uri"),
                "ResourceHelper must reject an invalid text URI");
  checks.expect(rejectsResourceBlob("not a uri", "aGVsbG8="),
                "ResourceHelper must reject an invalid blob URI");
  checks.expect(rejectsResourceBlob("file:///blob", "not-base64"),
                "ResourceHelper must reject invalid Base64");
  const std::optional<jsoncons::json> resource_json =
      CppMcp::readResourceResultToJson(text);
  checks.expect(
      resource_json.has_value() &&
          CppMcp::readResourceResultFromJson(*resource_json).has_value(),
      "ResourceHelper output must round-trip through production adapters");

  const CppMcp::CompletionResult completion = makeCompletionHelperResult();
  checks.expect(
      completion.values == std::vector<std::string>({"brief", "bullets"}) &&
          completion.total == std::optional<std::int64_t>(3) &&
          completion.hasMore == std::optional<bool>(true),
      "CompletionHelper must preserve order and truncation metadata");
  const CppMcp::CompletionResult no_matches =
      CppMcpServer::CompletionHelper::prefixMatches({"alpha"}, "z");
  checks.expect(no_matches.values.empty() &&
                    no_matches.total == std::optional<std::int64_t>(0) &&
                    no_matches.hasMore == std::optional<bool>(false),
                "CompletionHelper must describe an empty match set");

  std::vector<std::string> candidates;
  candidates.reserve(150);
  for (std::size_t index = 0; index < 150; ++index) {
    candidates.push_back("value-" + std::to_string(index));
  }
  const CppMcp::CompletionResult protocol_capped =
      CppMcpServer::CompletionHelper::prefixMatches(
          candidates, "value-", CppMcp::kMaxCompletionValues + 50);
  checks.expect(protocol_capped.values.size() == CppMcp::kMaxCompletionValues &&
                    protocol_capped.total == std::optional<std::int64_t>(150) &&
                    protocol_capped.hasMore == std::optional<bool>(true),
                "CompletionHelper must enforce the protocol cap");
  checks.expect(CppMcp::completionResultToJson(protocol_capped).has_value(),
                "protocol-capped Completion output must serialize");
  const CppMcp::CompletionResult exact =
      CppMcpServer::CompletionHelper::prefixMatches(
          std::vector<std::string>(candidates.begin(),
                                   candidates.begin() + 100),
          "value-");
  checks.expect(
      exact.values.size() == 100 && exact.hasMore == std::optional<bool>(false),
      "CompletionHelper must not mark an exact 100 values as truncated");
  const CppMcp::CompletionResult zero =
      CppMcpServer::CompletionHelper::prefixMatches(candidates, "value-", 0);
  checks.expect(zero.values.empty() &&
                    zero.total == std::optional<std::int64_t>(150) &&
                    zero.hasMore == std::optional<bool>(true),
                "CompletionHelper zero limit must retain total and hasMore");
  const std::optional<jsoncons::json> completion_json =
      CppMcp::completionResultToJson(completion);
  checks.expect(
      completion_json.has_value() &&
          CppMcp::completionResultFromJson(*completion_json).has_value(),
      "CompletionHelper output must round-trip through production adapters");
}

}  // namespace

int runServerHelperTests() {
  CheckContext checks;
  testJsonHelpers(checks);
  testToolHelpers(checks);
  testInputContextHelpers(checks);
  testResultHelpers(checks);
  return checks.passed() ? 0 : 1;
}

std::string serverHelperSchemaInstances() {
  jsoncons::json instances(jsoncons::json_object_arg);
  const std::optional<jsoncons::json> prompt =
      CppMcp::getPromptResultToJson(makePromptHelperResult());
  const std::optional<jsoncons::json> resource =
      CppMcp::readResourceResultToJson(makeResourceHelperResult());
  const std::optional<jsoncons::json> completion =
      CppMcp::completionResultToJson(makeCompletionHelperResult());
  if (!prompt.has_value() || !resource.has_value() || !completion.has_value()) {
    throw std::runtime_error("failed to serialize server helper schema cases");
  }
  instances["GetPromptResult"] = *prompt;
  instances["ReadResourceResult"] = *resource;
  instances["CompleteResult"] = *completion;
  return CppMcp::dumpCompact(instances);
}
