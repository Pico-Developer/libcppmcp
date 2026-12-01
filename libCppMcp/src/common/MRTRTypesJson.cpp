// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"
#include "common/MRTR.h"

#include <cmath>
#include <exception>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <limits>
#include <set>
#include <utility>

namespace CppMcp {
namespace {

bool appendMeta(jsoncons::json &target,
                const std::optional<std::string> &meta_jsonObj) {
  if (!meta_jsonObj.has_value()) {
    return true;
  }
  const std::optional<jsoncons::json> parsed = jsonObjToJson(*meta_jsonObj);
  if (!parsed.has_value()) {
    return false;
  }
  for (const auto &member : parsed->object_range()) {
    if (!isValidMetaKey(std::string(member.key()))) {
      return false;
    }
  }
  target[kKeyMeta] = *parsed;
  return true;
}

std::optional<std::string> parseMeta(const jsoncons::json &object,
                                     bool &valid) {
  const jsoncons::json *meta = findMember(object, kKeyMeta);
  if (meta == nullptr) {
    return std::nullopt;
  }
  if (!meta->is_object()) {
    valid = false;
    return std::nullopt;
  }
  for (const auto &member : meta->object_range()) {
    if (!isValidMetaKey(std::string(member.key()))) {
      valid = false;
      return std::nullopt;
    }
  }
  return jsonObjFromJson(*meta);
}

std::optional<std::string> optionalString(const jsoncons::json &object,
                                          const char *key, bool &valid) {
  const jsoncons::json *value = findMember(object, key);
  if (value == nullptr) {
    return std::nullopt;
  }
  if (!value->is_string()) {
    valid = false;
    return std::nullopt;
  }
  return value->as<std::string>();
}

bool parseStringArray(const jsoncons::json &object, const char *key,
                      std::vector<std::string> &target) {
  const jsoncons::json *array = findMember(object, key);
  if (array == nullptr) {
    return true;
  }
  if (!array->is_array()) {
    return false;
  }
  for (const jsoncons::json &value : array->array_range()) {
    if (!value.is_string()) {
      return false;
    }
    target.push_back(value.as<std::string>());
  }
  return true;
}

std::optional<jsoncons::json> samplingContentToJson(
    const SamplingContent &content) {
  if (std::holds_alternative<TextContent>(content.value)) {
    return contentBlockToJson(
        ContentBlock{std::get<TextContent>(content.value)});
  }
  if (std::holds_alternative<ImageContent>(content.value)) {
    return contentBlockToJson(
        ContentBlock{std::get<ImageContent>(content.value)});
  }
  if (std::holds_alternative<AudioContent>(content.value)) {
    return contentBlockToJson(
        ContentBlock{std::get<AudioContent>(content.value)});
  }
  if (std::holds_alternative<ToolUseContent>(content.value)) {
    const ToolUseContent &tool_use = std::get<ToolUseContent>(content.value);
    const std::optional<jsoncons::json> input =
        jsonObjToJson(tool_use.input_jsonObj);
    if (tool_use.id.empty() || tool_use.name.empty() || !input.has_value()) {
      return std::nullopt;
    }
    jsoncons::json result(jsoncons::json_object_arg);
    result["type"] = "tool_use";
    result["id"] = tool_use.id;
    result["name"] = tool_use.name;
    result["input"] = *input;
    return appendMeta(result, tool_use.meta_jsonObj)
               ? std::optional<jsoncons::json>(std::move(result))
               : std::nullopt;
  }

  const ToolResultContent &tool_result =
      std::get<ToolResultContent>(content.value);
  if (tool_result.toolUseId.empty()) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["type"] = "tool_result";
  result["toolUseId"] = tool_result.toolUseId;
  result["content"] = jsoncons::json::array();
  for (const ContentBlock &block : tool_result.content) {
    const std::optional<jsoncons::json> parsed = contentBlockToJson(block);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result["content"].push_back(*parsed);
  }
  if (tool_result.structuredContent_jsonval.has_value()) {
    const std::optional<jsoncons::json> structured =
        jsonValToJson(*tool_result.structuredContent_jsonval);
    if (!structured.has_value()) {
      return std::nullopt;
    }
    result["structuredContent"] = *structured;
  }
  if (tool_result.isError) {
    result["isError"] = true;
  }
  return appendMeta(result, tool_result.meta_jsonObj)
             ? std::optional<jsoncons::json>(std::move(result))
             : std::nullopt;
}

std::optional<SamplingContent> samplingContentFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *type = findMember(value, "type");
  if (type == nullptr || !type->is_string()) {
    return std::nullopt;
  }
  const std::string type_name = type->as<std::string>();
  if (type_name == "text" || type_name == "image" || type_name == "audio") {
    const std::optional<ContentBlock> parsed = contentBlockFromJson(value);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    SamplingContent result;
    if (std::holds_alternative<TextContent>(parsed->value)) {
      result.value = std::get<TextContent>(parsed->value);
    } else if (std::holds_alternative<ImageContent>(parsed->value)) {
      result.value = std::get<ImageContent>(parsed->value);
    } else if (std::holds_alternative<AudioContent>(parsed->value)) {
      result.value = std::get<AudioContent>(parsed->value);
    } else {
      return std::nullopt;
    }
    return result;
  }
  if (type_name == "tool_use") {
    const jsoncons::json *id = findMember(value, "id");
    const jsoncons::json *name = findMember(value, "name");
    const jsoncons::json *input = findMember(value, "input");
    if (id == nullptr || !id->is_string() || name == nullptr ||
        !name->is_string() || input == nullptr || !input->is_object()) {
      return std::nullopt;
    }
    bool valid = true;
    ToolUseContent tool_use;
    tool_use.id = id->as<std::string>();
    tool_use.name = name->as<std::string>();
    tool_use.input_jsonObj = jsonObjFromJson(*input);
    tool_use.meta_jsonObj = parseMeta(value, valid);
    return valid ? std::optional<SamplingContent>(
                       SamplingContent{std::move(tool_use)})
                 : std::nullopt;
  }
  if (type_name != "tool_result") {
    return std::nullopt;
  }
  const jsoncons::json *tool_use_id = findMember(value, "toolUseId");
  const jsoncons::json *content = findMember(value, "content");
  if (tool_use_id == nullptr || !tool_use_id->is_string() ||
      content == nullptr || !content->is_array()) {
    return std::nullopt;
  }
  bool valid = true;
  ToolResultContent tool_result;
  tool_result.toolUseId = tool_use_id->as<std::string>();
  for (const jsoncons::json &entry : content->array_range()) {
    const std::optional<ContentBlock> parsed = contentBlockFromJson(entry);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    tool_result.content.push_back(*parsed);
  }
  if (const jsoncons::json *structured =
          findMember(value, "structuredContent")) {
    tool_result.structuredContent_jsonval = jsonValFromJson(*structured);
  }
  if (const jsoncons::json *is_error = findMember(value, "isError")) {
    if (!is_error->is_bool()) {
      return std::nullopt;
    }
    tool_result.isError = is_error->as<bool>();
  }
  tool_result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<SamplingContent>(
                     SamplingContent{std::move(tool_result)})
               : std::nullopt;
}

std::optional<jsoncons::json> samplingContentsToJson(
    const std::vector<SamplingContent> &contents) {
  if (contents.size() == 1) {
    return samplingContentToJson(contents.front());
  }
  jsoncons::json result(jsoncons::json_array_arg);
  for (const SamplingContent &content : contents) {
    const std::optional<jsoncons::json> parsed = samplingContentToJson(content);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.push_back(*parsed);
  }
  return result;
}

bool parseSamplingContents(const jsoncons::json &value,
                           std::vector<SamplingContent> &contents) {
  if (value.is_array()) {
    for (const jsoncons::json &entry : value.array_range()) {
      const std::optional<SamplingContent> parsed =
          samplingContentFromJson(entry);
      if (!parsed.has_value()) {
        return false;
      }
      contents.push_back(*parsed);
    }
    return true;
  }
  const std::optional<SamplingContent> parsed = samplingContentFromJson(value);
  if (!parsed.has_value()) {
    return false;
  }
  contents.push_back(*parsed);
  return true;
}

bool isToolUse(const SamplingContent &content) {
  return std::holds_alternative<ToolUseContent>(content.value);
}

bool isToolResult(const SamplingContent &content) {
  return std::holds_alternative<ToolResultContent>(content.value);
}

bool validSamplingMessageSemantics(
    MessageRole role, const std::vector<SamplingContent> &contents) {
  bool has_tool_result = false;
  for (const SamplingContent &content : contents) {
    if (isToolUse(content) && role != MessageRole::Assistant) {
      return false;
    }
    if (isToolResult(content)) {
      if (role != MessageRole::User) {
        return false;
      }
      has_tool_result = true;
    }
  }
  if (!has_tool_result) {
    return true;
  }
  for (const SamplingContent &content : contents) {
    if (!isToolResult(content)) {
      return false;
    }
  }
  return true;
}

bool validSamplingConversation(const std::vector<SamplingMessage> &messages) {
  std::set<std::string> pending_tool_uses;
  std::set<std::string> seen_tool_uses;
  for (const SamplingMessage &message : messages) {
    if (!pending_tool_uses.empty()) {
      if (message.role != MessageRole::User || message.contents.empty()) {
        return false;
      }
      for (const SamplingContent &content : message.contents) {
        if (!isToolResult(content) ||
            pending_tool_uses.erase(
                std::get<ToolResultContent>(content.value).toolUseId) != 1) {
          return false;
        }
      }
      if (!pending_tool_uses.empty()) {
        return false;
      }
      continue;
    }
    for (const SamplingContent &content : message.contents) {
      if (isToolResult(content)) {
        return false;
      }
      if (isToolUse(content)) {
        const std::string &id = std::get<ToolUseContent>(content.value).id;
        if (!seen_tool_uses.insert(id).second ||
            !pending_tool_uses.insert(id).second) {
          return false;
        }
      }
    }
  }
  return pending_tool_uses.empty();
}

std::optional<jsoncons::json> samplingMessageToJson(
    const SamplingMessage &message) {
  const std::optional<jsoncons::json> contents =
      samplingContentsToJson(message.contents);
  if (!contents.has_value() ||
      !validSamplingMessageSemantics(message.role, message.contents)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["role"] = toString(message.role);
  result["content"] = *contents;
  return appendMeta(result, message.meta_jsonObj)
             ? std::optional<jsoncons::json>(std::move(result))
             : std::nullopt;
}

std::optional<SamplingMessage> samplingMessageFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *role = findMember(value, "role");
  const jsoncons::json *content = findMember(value, "content");
  if (role == nullptr || !role->is_string() || content == nullptr) {
    return std::nullopt;
  }
  const std::optional<MessageRole> parsed_role =
      parseMessageRole(role->as<std::string>());
  if (!parsed_role.has_value()) {
    return std::nullopt;
  }
  bool valid = true;
  SamplingMessage result;
  result.role = *parsed_role;
  result.meta_jsonObj = parseMeta(value, valid);
  if (!valid || !parseSamplingContents(*content, result.contents) ||
      !validSamplingMessageSemantics(result.role, result.contents)) {
    return std::nullopt;
  }
  return result;
}

std::optional<jsoncons::json> modelHintToJson(const ModelHint &hint) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (hint.name.has_value()) {
    result["name"] = *hint.name;
  }
  for (const auto &entry : hint.additional_jsonval) {
    if (entry.first == "name") {
      return std::nullopt;
    }
    const std::optional<jsoncons::json> parsed = jsonValToJson(entry.second);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result[entry.first] = *parsed;
  }
  return result;
}

std::optional<ModelHint> modelHintFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  bool valid = true;
  ModelHint result;
  result.name = optionalString(value, "name", valid);
  if (!valid) {
    return std::nullopt;
  }
  for (const auto &member : value.object_range()) {
    if (member.key() != "name") {
      result.additional_jsonval.emplace(std::string(member.key()),
                                        jsonValFromJson(member.value()));
    }
  }
  return result;
}

bool validPriority(const std::optional<double> &value) {
  return !value.has_value() ||
         (std::isfinite(*value) && *value >= 0.0 && *value <= 1.0);
}

std::optional<jsoncons::json> modelPreferencesToJson(
    const ModelPreferences &preferences) {
  if (!validPriority(preferences.costPriority) ||
      !validPriority(preferences.speedPriority) ||
      !validPriority(preferences.intelligencePriority)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  if (!preferences.hints.empty()) {
    result["hints"] = jsoncons::json::array();
    for (const ModelHint &hint : preferences.hints) {
      const std::optional<jsoncons::json> parsed = modelHintToJson(hint);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result["hints"].push_back(*parsed);
    }
  }
  if (preferences.costPriority.has_value()) {
    result["costPriority"] = *preferences.costPriority;
  }
  if (preferences.speedPriority.has_value()) {
    result["speedPriority"] = *preferences.speedPriority;
  }
  if (preferences.intelligencePriority.has_value()) {
    result["intelligencePriority"] = *preferences.intelligencePriority;
  }
  return result;
}

std::optional<ModelPreferences> modelPreferencesFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  ModelPreferences result;
  if (const jsoncons::json *hints = findMember(value, "hints")) {
    if (!hints->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &hint : hints->array_range()) {
      const std::optional<ModelHint> parsed = modelHintFromJson(hint);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result.hints.push_back(*parsed);
    }
  }
  for (const char *key :
       {"costPriority", "speedPriority", "intelligencePriority"}) {
    const jsoncons::json *priority = findMember(value, key);
    if (priority == nullptr) {
      continue;
    }
    if (!priority->is_number() || !std::isfinite(priority->as<double>()) ||
        priority->as<double>() < 0.0 || priority->as<double>() > 1.0) {
      return std::nullopt;
    }
    if (std::string(key) == "costPriority") {
      result.costPriority = priority->as<double>();
    } else if (std::string(key) == "speedPriority") {
      result.speedPriority = priority->as<double>();
    } else {
      result.intelligencePriority = priority->as<double>();
    }
  }
  return result;
}

const char *toolChoiceToString(SamplingToolChoice choice) {
  switch (choice) {
    case SamplingToolChoice::Auto:
      return "auto";
    case SamplingToolChoice::Required:
      return "required";
    case SamplingToolChoice::None:
      return "none";
  }
  return "";
}

std::optional<SamplingToolChoice> toolChoiceFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *mode = findMember(value, "mode");
  if (mode == nullptr) {
    return SamplingToolChoice::Auto;
  }
  if (!mode->is_string()) {
    return std::nullopt;
  }
  const std::string parsed = mode->as<std::string>();
  if (parsed == "auto") {
    return SamplingToolChoice::Auto;
  }
  if (parsed == "required") {
    return SamplingToolChoice::Required;
  }
  if (parsed == "none") {
    return SamplingToolChoice::None;
  }
  return std::nullopt;
}

std::optional<jsoncons::json> toolDefinitionToJson(const ToolDefinition &tool) {
  const std::optional<jsoncons::json> input =
      jsonObjToJson(tool.inputSchema_jsonObj);
  const jsoncons::json *input_type =
      input.has_value() ? findMember(*input, "type") : nullptr;
  if (tool.name.empty() || !input.has_value() || input_type == nullptr ||
      !input_type->is_string() || input_type->as<std::string>() != "object") {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["name"] = tool.name;
  result["inputSchema"] = *input;
  if (tool.title.has_value()) {
    result["title"] = *tool.title;
  }
  if (tool.description.has_value()) {
    result["description"] = *tool.description;
  }
  if (tool.outputSchema_jsonObj.has_value()) {
    const std::optional<jsoncons::json> output =
        jsonObjToJson(*tool.outputSchema_jsonObj);
    if (!output.has_value()) {
      return std::nullopt;
    }
    result["outputSchema"] = *output;
  }
  if (!tool.icons.empty()) {
    result["icons"] = jsoncons::json::array();
    for (const Icon &icon : tool.icons) {
      const std::optional<jsoncons::json> parsed = iconToJson(icon);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result["icons"].push_back(*parsed);
    }
  }
  jsoncons::json annotations(jsoncons::json_object_arg);
  if (tool.annotations.title.has_value()) {
    annotations["title"] = *tool.annotations.title;
  }
  if (tool.annotations.readOnlyHint.has_value()) {
    annotations["readOnlyHint"] = *tool.annotations.readOnlyHint;
  }
  if (tool.annotations.destructiveHint.has_value()) {
    annotations["destructiveHint"] = *tool.annotations.destructiveHint;
  }
  if (tool.annotations.idempotentHint.has_value()) {
    annotations["idempotentHint"] = *tool.annotations.idempotentHint;
  }
  if (tool.annotations.openWorldHint.has_value()) {
    annotations["openWorldHint"] = *tool.annotations.openWorldHint;
  }
  if (!annotations.empty()) {
    result["annotations"] = std::move(annotations);
  }
  if (tool.taskSupport.has_value()) {
    result["execution"]["taskSupport"] = toString(*tool.taskSupport);
  }
  return appendMeta(result, tool.meta_jsonObj)
             ? std::optional<jsoncons::json>(std::move(result))
             : std::nullopt;
}

std::optional<ToolDefinition> toolDefinitionFromJson(
    const jsoncons::json &value) {
  jsoncons::json wrapper(jsoncons::json_object_arg);
  wrapper[kKeyResultType] = kResultTypeComplete;
  wrapper["ttlMs"] = 0;
  wrapper["cacheScope"] = "private";
  wrapper["tools"] = jsoncons::json::array({value});
  const std::optional<ListToolsResult> parsed =
      listToolsResultFromJson(wrapper);
  return parsed.has_value() && parsed->tools.size() == 1
             ? std::optional<ToolDefinition>(parsed->tools.front())
             : std::nullopt;
}

std::optional<jsoncons::json> createMessageParamsToJson(
    const CreateMessageParams &params) {
  if (params.maxTokens < 0 ||
      !std::isfinite(params.temperature.value_or(0.0)) ||
      !validSamplingConversation(params.messages)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["messages"] = jsoncons::json::array();
  for (const SamplingMessage &message : params.messages) {
    const std::optional<jsoncons::json> parsed = samplingMessageToJson(message);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result["messages"].push_back(*parsed);
  }
  result["maxTokens"] = params.maxTokens;
  if (params.modelPreferences.has_value() &&
      !params.modelPreferences->empty()) {
    const std::optional<jsoncons::json> preferences =
        modelPreferencesToJson(*params.modelPreferences);
    if (!preferences.has_value()) {
      return std::nullopt;
    }
    result["modelPreferences"] = *preferences;
  }
  if (params.systemPrompt.has_value()) {
    result["systemPrompt"] = *params.systemPrompt;
  }
  if (params.includeContext.has_value()) {
    if (*params.includeContext != "none" &&
        *params.includeContext != "thisServer" &&
        *params.includeContext != "allServers") {
      return std::nullopt;
    }
    result["includeContext"] = *params.includeContext;
  }
  if (params.temperature.has_value()) {
    result["temperature"] = *params.temperature;
  }
  if (!params.stopSequences.empty()) {
    result["stopSequences"] = params.stopSequences;
  }
  if (params.metadata_jsonObj.has_value()) {
    const std::optional<jsoncons::json> metadata =
        jsonObjToJson(*params.metadata_jsonObj);
    if (!metadata.has_value()) {
      return std::nullopt;
    }
    result["metadata"] = *metadata;
  }
  if (!params.tools.empty()) {
    result["tools"] = jsoncons::json::array();
    for (const ToolDefinition &tool : params.tools) {
      const std::optional<jsoncons::json> parsed = toolDefinitionToJson(tool);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result["tools"].push_back(*parsed);
    }
  }
  if (params.toolChoice.has_value()) {
    result["toolChoice"]["mode"] = toolChoiceToString(*params.toolChoice);
  }
  return result;
}

std::optional<CreateMessageParams> createMessageParamsFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *messages = findMember(value, "messages");
  const jsoncons::json *max_tokens = findMember(value, "maxTokens");
  if (messages == nullptr || !messages->is_array() || max_tokens == nullptr ||
      (!max_tokens->is_int64() && !max_tokens->is_uint64())) {
    return std::nullopt;
  }
  std::optional<std::int64_t> parsed_max_tokens;
  if (max_tokens->is_int64() && max_tokens->as<std::int64_t>() >= 0) {
    parsed_max_tokens = max_tokens->as<std::int64_t>();
  } else if (max_tokens->is_uint64() &&
             max_tokens->as<std::uint64_t>() <=
                 static_cast<std::uint64_t>(
                     std::numeric_limits<std::int64_t>::max())) {
    parsed_max_tokens =
        static_cast<std::int64_t>(max_tokens->as<std::uint64_t>());
  }
  if (!parsed_max_tokens.has_value()) {
    return std::nullopt;
  }
  CreateMessageParams result;
  result.maxTokens = *parsed_max_tokens;
  for (const jsoncons::json &message : messages->array_range()) {
    const std::optional<SamplingMessage> parsed =
        samplingMessageFromJson(message);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.messages.push_back(*parsed);
  }
  if (const jsoncons::json *preferences =
          findMember(value, "modelPreferences")) {
    result.modelPreferences = modelPreferencesFromJson(*preferences);
    if (!result.modelPreferences.has_value()) {
      return std::nullopt;
    }
  }
  bool valid = true;
  result.systemPrompt = optionalString(value, "systemPrompt", valid);
  result.includeContext = optionalString(value, "includeContext", valid);
  if (!valid ||
      (result.includeContext.has_value() && *result.includeContext != "none" &&
       *result.includeContext != "thisServer" &&
       *result.includeContext != "allServers") ||
      !parseStringArray(value, "stopSequences", result.stopSequences)) {
    return std::nullopt;
  }
  if (const jsoncons::json *temperature = findMember(value, "temperature")) {
    if (!temperature->is_number() ||
        !std::isfinite(temperature->as<double>())) {
      return std::nullopt;
    }
    result.temperature = temperature->as<double>();
  }
  if (const jsoncons::json *metadata = findMember(value, "metadata")) {
    if (!metadata->is_object()) {
      return std::nullopt;
    }
    result.metadata_jsonObj = jsonObjFromJson(*metadata);
  }
  if (const jsoncons::json *tools = findMember(value, "tools")) {
    if (!tools->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &tool : tools->array_range()) {
      const std::optional<ToolDefinition> parsed = toolDefinitionFromJson(tool);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result.tools.push_back(*parsed);
    }
  }
  if (const jsoncons::json *tool_choice = findMember(value, "toolChoice")) {
    result.toolChoice = toolChoiceFromJson(*tool_choice);
    if (!result.toolChoice.has_value()) {
      return std::nullopt;
    }
  }
  return validSamplingConversation(result.messages)
             ? std::optional<CreateMessageParams>(std::move(result))
             : std::nullopt;
}

bool validOptionalString(const jsoncons::json &object, const char *key) {
  const jsoncons::json *member = findMember(object, key);
  return member == nullptr || member->is_string();
}

bool isInteger(const jsoncons::json &value) {
  return value.is_int64() || value.is_uint64();
}

bool validStringArray(const jsoncons::json &value) {
  if (!value.is_array()) {
    return false;
  }
  for (const jsoncons::json &entry : value.array_range()) {
    if (!entry.is_string()) {
      return false;
    }
  }
  return true;
}

bool validTitledChoices(const jsoncons::json &schema, const char *key) {
  const jsoncons::json *choices = findMember(schema, key);
  if (choices == nullptr || !choices->is_array()) {
    return false;
  }
  for (const jsoncons::json &choice : choices->array_range()) {
    const jsoncons::json *constant =
        choice.is_object() ? findMember(choice, "const") : nullptr;
    const jsoncons::json *title =
        choice.is_object() ? findMember(choice, "title") : nullptr;
    if (constant == nullptr || !constant->is_string() || title == nullptr ||
        !title->is_string()) {
      return false;
    }
  }
  return true;
}

bool validPrimitiveSchema(const jsoncons::json &schema) {
  const jsoncons::json *type = findMember(schema, "type");
  if (!schema.is_object() || type == nullptr || !type->is_string() ||
      !validOptionalString(schema, "title") ||
      !validOptionalString(schema, "description")) {
    return false;
  }
  const std::string type_name = type->as<std::string>();
  if (type_name == "boolean") {
    const jsoncons::json *default_value = findMember(schema, "default");
    return default_value == nullptr || default_value->is_bool();
  }
  if (type_name == "number" || type_name == "integer") {
    for (const char *key : {"minimum", "maximum", "default"}) {
      const jsoncons::json *member = findMember(schema, key);
      if (member != nullptr &&
          (!member->is_number() || !std::isfinite(member->as<double>()))) {
        return false;
      }
    }
    return true;
  }
  if (type_name == "string") {
    for (const char *key : {"minLength", "maxLength"}) {
      const jsoncons::json *member = findMember(schema, key);
      if (member != nullptr && !isInteger(*member)) {
        return false;
      }
    }
    if (!validOptionalString(schema, "format") ||
        !validOptionalString(schema, "default")) {
      return false;
    }
    const jsoncons::json *format = findMember(schema, "format");
    if (format != nullptr) {
      const std::string name = format->as<std::string>();
      if (name != "date" && name != "date-time" && name != "email" &&
          name != "uri") {
        return false;
      }
    }
    const jsoncons::json *values = findMember(schema, "enum");
    const jsoncons::json *one_of = findMember(schema, "oneOf");
    const jsoncons::json *names = findMember(schema, "enumNames");
    return (values == nullptr || validStringArray(*values)) &&
           (one_of == nullptr || validTitledChoices(schema, "oneOf")) &&
           (names == nullptr || validStringArray(*names)) &&
           (names == nullptr || values != nullptr);
  }
  if (type_name != "array") {
    return false;
  }
  const jsoncons::json *items = findMember(schema, "items");
  if (items == nullptr || !items->is_object()) {
    return false;
  }
  const jsoncons::json *values = findMember(*items, "enum");
  const jsoncons::json *any_of = findMember(*items, "anyOf");
  if (values != nullptr &&
      (!validStringArray(*values) ||
       items->get_value_or<std::string>("type", std::string()) != "string")) {
    return false;
  }
  if (any_of != nullptr && !validTitledChoices(*items, "anyOf")) {
    return false;
  }
  if (values == nullptr && any_of == nullptr) {
    return false;
  }
  for (const char *key : {"minItems", "maxItems"}) {
    const jsoncons::json *member = findMember(schema, key);
    if (member != nullptr && !isInteger(*member)) {
      return false;
    }
  }
  const jsoncons::json *default_value = findMember(schema, "default");
  return default_value == nullptr || validStringArray(*default_value);
}

bool validRequestedSchema(const jsoncons::json &schema) {
  if (!schema.is_object() ||
      schema.get_value_or<std::string>("type", std::string()) != "object" ||
      !validOptionalString(schema, "$schema")) {
    return false;
  }
  const jsoncons::json *properties = findMember(schema, "properties");
  if (properties == nullptr || !properties->is_object()) {
    return false;
  }
  const jsoncons::json *required = findMember(schema, "required");
  if (required != nullptr && !validStringArray(*required)) {
    return false;
  }
  for (const auto &property : properties->object_range()) {
    if (!validPrimitiveSchema(property.value())) {
      return false;
    }
  }
  return true;
}

jsoncons::json elicitationContentToJson(
    const std::map<std::string, ElicitationValue> &content) {
  jsoncons::json result(jsoncons::json_object_arg);
  for (const auto &entry : content) {
    std::visit(
        [&result, &entry](const auto &value) { result[entry.first] = value; },
        entry.second);
  }
  return result;
}

std::optional<std::map<std::string, ElicitationValue>>
elicitationContentFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  std::map<std::string, ElicitationValue> result;
  for (const auto &member : value.object_range()) {
    const jsoncons::json &entry = member.value();
    if (entry.is_string()) {
      result.emplace(std::string(member.key()), entry.as<std::string>());
    } else if (entry.is_int64()) {
      result.emplace(std::string(member.key()), entry.as<std::int64_t>());
    } else if (entry.is_uint64()) {
      result.emplace(std::string(member.key()), entry.as<std::uint64_t>());
    } else if (entry.is_bool()) {
      result.emplace(std::string(member.key()), entry.as<bool>());
    } else if (entry.is_array() && validStringArray(entry)) {
      result.emplace(std::string(member.key()),
                     entry.as<std::vector<std::string>>());
    } else {
      return std::nullopt;
    }
  }
  return result;
}

std::optional<jsoncons::json> rootToJson(const Root &root) {
  if (root.uri.rfind("file://", 0) != 0 || !isValidUri(root.uri)) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["uri"] = root.uri;
  if (root.name.has_value()) {
    result["name"] = *root.name;
  }
  return appendMeta(result, root.meta_jsonObj)
             ? std::optional<jsoncons::json>(std::move(result))
             : std::nullopt;
}

std::optional<Root> rootFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *uri = findMember(value, "uri");
  if (uri == nullptr || !uri->is_string() ||
      uri->as<std::string>().rfind("file://", 0) != 0 ||
      !isValidUri(uri->as<std::string>())) {
    return std::nullopt;
  }
  bool valid = true;
  Root result;
  result.uri = uri->as<std::string>();
  result.name = optionalString(value, "name", valid);
  result.meta_jsonObj = parseMeta(value, valid);
  return valid ? std::optional<Root>(std::move(result)) : std::nullopt;
}

}  // namespace

SamplingContent SamplingContent::makeText(std::string text) {
  return SamplingContent{
      TextContent{std::move(text), std::nullopt, std::nullopt}};
}

std::optional<std::string> SamplingContent::text() const {
  return std::holds_alternative<TextContent>(value)
             ? std::optional<std::string>(std::get<TextContent>(value).text)
             : std::nullopt;
}

bool ModelPreferences::empty() const {
  return hints.empty() && !costPriority.has_value() &&
         !speedPriority.has_value() && !intelligencePriority.has_value();
}

bool CreateMessageParams::wantsTools() const {
  return !tools.empty() || toolChoice.has_value();
}

std::optional<jsoncons::json> createMessageResultToJson(
    const CreateMessageResult &result) {
  const std::optional<jsoncons::json> contents =
      samplingContentsToJson(result.contents);
  if (!contents.has_value() || result.model.empty() ||
      !validSamplingMessageSemantics(result.role, result.contents)) {
    return std::nullopt;
  }
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized["role"] = toString(result.role);
  serialized["content"] = *contents;
  serialized["model"] = result.model;
  if (result.stopReason.has_value()) {
    serialized["stopReason"] = *result.stopReason;
  }
  return appendMeta(serialized, result.meta_jsonObj)
             ? std::optional<jsoncons::json>(std::move(serialized))
             : std::nullopt;
}

std::optional<CreateMessageResult> createMessageResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *role = findMember(value, "role");
  const jsoncons::json *content = findMember(value, "content");
  const jsoncons::json *model = findMember(value, "model");
  if (role == nullptr || !role->is_string() || content == nullptr ||
      model == nullptr || !model->is_string()) {
    return std::nullopt;
  }
  const std::optional<MessageRole> parsed_role =
      parseMessageRole(role->as<std::string>());
  if (!parsed_role.has_value()) {
    return std::nullopt;
  }
  bool valid = true;
  CreateMessageResult result;
  result.role = *parsed_role;
  result.model = model->as<std::string>();
  result.stopReason = optionalString(value, "stopReason", valid);
  result.meta_jsonObj = parseMeta(value, valid);
  if (!valid || !parseSamplingContents(*content, result.contents) ||
      !validSamplingMessageSemantics(result.role, result.contents)) {
    return std::nullopt;
  }
  return result;
}

std::optional<jsoncons::json> elicitResultToJson(const ElicitResult &result) {
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized["action"] = toString(result.action);
  if (result.action == ElicitationAction::Accept &&
      result.content.has_value()) {
    serialized["content"] = elicitationContentToJson(*result.content);
  } else if (result.content.has_value()) {
    return std::nullopt;
  }
  return serialized;
}

std::optional<ElicitResult> elicitResultFromJson(const ElicitRequest &request,
                                                 const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *action = findMember(value, "action");
  if (action == nullptr || !action->is_string()) {
    return std::nullopt;
  }
  const std::optional<ElicitationAction> parsed_action =
      parseElicitationAction(action->as<std::string>());
  if (!parsed_action.has_value()) {
    return std::nullopt;
  }
  ElicitResult result;
  result.action = *parsed_action;
  const jsoncons::json *content = findMember(value, "content");
  if (request.mode == ElicitationMode::Url) {
    return content == nullptr ? std::optional<ElicitResult>(result)
                              : std::nullopt;
  }
  if (content != nullptr) {
    result.content = elicitationContentFromJson(*content);
    if (!result.content.has_value() ||
        result.action != ElicitationAction::Accept) {
      return std::nullopt;
    }
  }
  if (result.action != ElicitationAction::Accept) {
    return result;
  }
  if (!result.content.has_value()) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> schema =
      jsonObjToJson(request.requestedSchema_jsonObj);
  if (!schema.has_value() || !validRequestedSchema(*schema)) {
    return std::nullopt;
  }
  try {
    auto validator = jsoncons::jsonschema::make_json_schema(*schema);
    return validator.is_valid(*content) ? std::optional<ElicitResult>(result)
                                        : std::nullopt;
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

std::optional<jsoncons::json> listRootsResultToJson(
    const ListRootsResult &result) {
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized["roots"] = jsoncons::json::array();
  for (const Root &root : result.roots) {
    const std::optional<jsoncons::json> parsed = rootToJson(root);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    serialized["roots"].push_back(*parsed);
  }
  return serialized;
}

std::optional<ListRootsResult> listRootsResultFromJson(
    const jsoncons::json &value) {
  const jsoncons::json *roots =
      value.is_object() ? findMember(value, "roots") : nullptr;
  if (roots == nullptr || !roots->is_array()) {
    return std::nullopt;
  }
  ListRootsResult result;
  for (const jsoncons::json &entry : roots->array_range()) {
    const std::optional<Root> parsed = rootFromJson(entry);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.roots.push_back(*parsed);
  }
  return result;
}

std::optional<jsoncons::json> inputRequestToJson(const InputRequest &request) {
  if (std::holds_alternative<CreateMessageRequest>(request.value)) {
    jsoncons::json serialized(jsoncons::json_object_arg);
    serialized[kKeyMethod] = toString(MethodNames::SamplingCreateMessage);
    const std::optional<jsoncons::json> params = createMessageParamsToJson(
        std::get<CreateMessageRequest>(request.value).params);
    if (!params.has_value()) {
      return std::nullopt;
    }
    serialized[kKeyParams] = *params;
    return serialized;
  }
  if (std::holds_alternative<ElicitRequest>(request.value)) {
    const ElicitRequest &elicitation = std::get<ElicitRequest>(request.value);
    jsoncons::json serialized(jsoncons::json_object_arg);
    serialized[kKeyMethod] = toString(MethodNames::ElicitationCreate);
    serialized[kKeyParams]["mode"] = toString(elicitation.mode);
    serialized[kKeyParams]["message"] = elicitation.message;
    if (elicitation.mode == ElicitationMode::Form) {
      const std::optional<jsoncons::json> schema =
          jsonObjToJson(elicitation.requestedSchema_jsonObj);
      if (!schema.has_value() || !validRequestedSchema(*schema)) {
        return std::nullopt;
      }
      serialized[kKeyParams]["requestedSchema"] = *schema;
    } else if (isValidUri(elicitation.url)) {
      serialized[kKeyParams]["url"] = elicitation.url;
    } else {
      return std::nullopt;
    }
    return serialized;
  }
  if (std::holds_alternative<ListRootsRequest>(request.value)) {
    jsoncons::json serialized(jsoncons::json_object_arg);
    serialized[kKeyMethod] = toString(MethodNames::RootsList);
    const ListRootsRequest &roots = std::get<ListRootsRequest>(request.value);
    if (roots.meta_jsonObj.has_value() &&
        !appendMeta(serialized[kKeyParams], roots.meta_jsonObj)) {
      return std::nullopt;
    }
    return serialized;
  }
  const CustomInputRequest &custom =
      std::get<CustomInputRequest>(request.value);
  if (custom.method.empty() ||
      custom.method == toString(MethodNames::SamplingCreateMessage) ||
      custom.method == toString(MethodNames::ElicitationCreate) ||
      custom.method == toString(MethodNames::RootsList)) {
    return std::nullopt;
  }
  jsoncons::json serialized(jsoncons::json_object_arg);
  serialized[kKeyMethod] = custom.method;
  if (custom.params_jsonObj.has_value()) {
    const std::optional<jsoncons::json> params =
        jsonObjToJson(*custom.params_jsonObj);
    if (!params.has_value()) {
      return std::nullopt;
    }
    serialized[kKeyParams] = *params;
  }
  return serialized;
}

std::optional<InputRequest> inputRequestFromJson(const jsoncons::json &value,
                                                 bool allow_custom) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *method = findMember(value, kKeyMethod);
  const jsoncons::json *params = findMember(value, kKeyParams);
  if (method == nullptr || !method->is_string() ||
      (params != nullptr && !params->is_object())) {
    return std::nullopt;
  }
  const std::string method_name = method->as<std::string>();
  if (method_name.empty()) {
    return std::nullopt;
  }
  if (method_name == toString(MethodNames::SamplingCreateMessage)) {
    if (params == nullptr) {
      return std::nullopt;
    }
    const std::optional<CreateMessageParams> parsed =
        createMessageParamsFromJson(*params);
    return parsed.has_value() ? std::optional<InputRequest>(
                                    InputRequest{CreateMessageRequest{*parsed}})
                              : std::nullopt;
  }
  if (method_name == toString(MethodNames::ElicitationCreate)) {
    if (params == nullptr) {
      return std::nullopt;
    }
    const jsoncons::json *message = findMember(*params, "message");
    const jsoncons::json *mode = findMember(*params, "mode");
    if (message == nullptr || !message->is_string() ||
        (mode != nullptr && !mode->is_string())) {
      return std::nullopt;
    }
    const std::string mode_name =
        mode == nullptr ? "form" : mode->as<std::string>();
    const std::optional<ElicitationMode> parsed_mode =
        parseElicitationMode(mode_name);
    if (!parsed_mode.has_value()) {
      return std::nullopt;
    }
    ElicitRequest request;
    request.mode = *parsed_mode;
    request.message = message->as<std::string>();
    if (request.mode == ElicitationMode::Form) {
      const jsoncons::json *schema = findMember(*params, "requestedSchema");
      if (schema == nullptr || !validRequestedSchema(*schema)) {
        return std::nullopt;
      }
      request.requestedSchema_jsonObj = jsonObjFromJson(*schema);
    } else {
      const jsoncons::json *url = findMember(*params, "url");
      if (url == nullptr || !url->is_string() ||
          !isValidUri(url->as<std::string>())) {
        return std::nullopt;
      }
      request.url = url->as<std::string>();
    }
    return InputRequest{std::move(request)};
  }
  if (method_name == toString(MethodNames::RootsList)) {
    bool valid = true;
    ListRootsRequest request;
    if (params != nullptr) {
      request.meta_jsonObj = parseMeta(*params, valid);
    }
    return valid ? std::optional<InputRequest>(InputRequest{std::move(request)})
                 : std::nullopt;
  }
  if (!allow_custom) {
    return std::nullopt;
  }
  CustomInputRequest request;
  request.method = method_name;
  if (params != nullptr) {
    request.params_jsonObj = jsonObjFromJson(*params);
  }
  return InputRequest{std::move(request)};
}

std::optional<jsoncons::json> inputResponseToJson(
    const InputResponse &response) {
  if (std::holds_alternative<CreateMessageResult>(response.value)) {
    return createMessageResultToJson(
        std::get<CreateMessageResult>(response.value));
  }
  if (std::holds_alternative<ElicitResult>(response.value)) {
    return elicitResultToJson(std::get<ElicitResult>(response.value));
  }
  if (std::holds_alternative<ListRootsResult>(response.value)) {
    return listRootsResultToJson(std::get<ListRootsResult>(response.value));
  }
  return jsonObjToJson(std::get<std::string>(response.value));
}

std::optional<InputResponse> inputResponseFromJson(
    const InputRequest &request, const jsoncons::json &value) {
  if (std::holds_alternative<CreateMessageRequest>(request.value)) {
    const std::optional<CreateMessageResult> parsed =
        createMessageResultFromJson(value);
    return parsed.has_value()
               ? std::optional<InputResponse>(InputResponse{*parsed})
               : std::nullopt;
  }
  if (std::holds_alternative<ElicitRequest>(request.value)) {
    const std::optional<ElicitResult> parsed =
        elicitResultFromJson(std::get<ElicitRequest>(request.value), value);
    return parsed.has_value()
               ? std::optional<InputResponse>(InputResponse{*parsed})
               : std::nullopt;
  }
  if (std::holds_alternative<ListRootsRequest>(request.value)) {
    const std::optional<ListRootsResult> parsed =
        listRootsResultFromJson(value);
    return parsed.has_value()
               ? std::optional<InputResponse>(InputResponse{*parsed})
               : std::nullopt;
  }
  return value.is_object() ? std::optional<InputResponse>(
                                 InputResponse{jsonObjFromJson(value)})
                           : std::nullopt;
}

InputRequest makeSamplingInputRequest(const CreateMessageParams &params) {
  return InputRequest{CreateMessageRequest{params}};
}

void addSamplingInputRequest(InputRequiredResult &required,
                             const std::string &key,
                             const CreateMessageParams &params) {
  required.inputRequests[key] = makeSamplingInputRequest(params);
}

InputRequiredResult requestSampling(const std::string &key,
                                    const CreateMessageParams &params,
                                    const std::string &requestState) {
  InputRequiredResult result;
  result.requestState = requestState;
  addSamplingInputRequest(result, key, params);
  return result;
}

InputRequest makeElicitationInputRequest(const ElicitRequest &request) {
  return InputRequest{request};
}

InputRequiredResult requestElicitation(const std::string &key,
                                       const ElicitRequest &request,
                                       const std::string &requestState) {
  InputRequiredResult result;
  result.requestState = requestState;
  result.inputRequests[key] = makeElicitationInputRequest(request);
  return result;
}

InputRequest makeRootsInputRequest() {
  return InputRequest{ListRootsRequest{}};
}

InputRequiredResult requestRoots(const std::string &key,
                                 const std::string &requestState) {
  InputRequiredResult result;
  result.requestState = requestState;
  result.inputRequests[key] = makeRootsInputRequest();
  return result;
}

std::optional<CreateMessageResult> parseCreateMessageResult(
    const std::string &response_jsonObj) {
  const std::optional<jsoncons::json> parsed = jsonObjToJson(response_jsonObj);
  return parsed.has_value() ? createMessageResultFromJson(*parsed)
                            : std::nullopt;
}

std::optional<ElicitResult> parseElicitResult(
    const ElicitRequest &request, const std::string &response_jsonObj) {
  const std::optional<jsoncons::json> parsed = jsonObjToJson(response_jsonObj);
  return parsed.has_value() ? elicitResultFromJson(request, *parsed)
                            : std::nullopt;
}

std::optional<ListRootsResult> parseListRootsResult(
    const std::string &response_jsonObj) {
  const std::optional<jsoncons::json> parsed = jsonObjToJson(response_jsonObj);
  return parsed.has_value() ? listRootsResultFromJson(*parsed) : std::nullopt;
}

}  // namespace CppMcp
