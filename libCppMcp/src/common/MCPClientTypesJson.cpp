// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace CppMcp {
namespace {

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

std::optional<std::string> optionalMeta(const jsoncons::json &object,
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
    if (member.key() == kMetaServerInfo &&
        !implementationFromJson(member.value()).has_value()) {
      valid = false;
      return std::nullopt;
    }
  }
  return jsonObjFromJson(*meta);
}

bool parseIcons(const jsoncons::json &object, std::vector<Icon> &icons) {
  const jsoncons::json *values = findMember(object, "icons");
  if (values == nullptr) {
    return true;
  }
  if (!values->is_array()) {
    return false;
  }
  for (const jsoncons::json &value : values->array_range()) {
    const std::optional<Icon> icon = iconFromJson(value);
    if (!icon.has_value()) {
      return false;
    }
    icons.push_back(*icon);
  }
  return true;
}

bool parseAnnotations(const jsoncons::json &object, Annotations &annotations) {
  const jsoncons::json *value = findMember(object, "annotations");
  if (value == nullptr) {
    return true;
  }
  const std::optional<Annotations> parsed = annotationsFromJson(*value);
  if (!parsed.has_value()) {
    return false;
  }
  annotations = *parsed;
  return true;
}

std::optional<ToolAnnotations> toolAnnotationsFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  ToolAnnotations result;
  bool valid = true;
  result.title = optionalString(value, "title", valid);
  for (const char *key :
       {"readOnlyHint", "destructiveHint", "idempotentHint", "openWorldHint"}) {
    const jsoncons::json *flag = findMember(value, key);
    if (flag != nullptr && !flag->is_bool()) {
      return std::nullopt;
    }
    if (flag == nullptr) {
      continue;
    }
    if (std::string(key) == "readOnlyHint") {
      result.readOnlyHint = flag->as<bool>();
    } else if (std::string(key) == "destructiveHint") {
      result.destructiveHint = flag->as<bool>();
    } else if (std::string(key) == "idempotentHint") {
      result.idempotentHint = flag->as<bool>();
    } else {
      result.openWorldHint = flag->as<bool>();
    }
  }
  return valid ? std::optional<ToolAnnotations>(std::move(result))
               : std::nullopt;
}

bool parseCacheFields(const jsoncons::json &value, std::uint64_t &ttl_ms,
                      CacheScope &scope) {
  const jsoncons::json *ttl = findMember(value, "ttlMs");
  const jsoncons::json *cache_scope = findMember(value, "cacheScope");
  if (ttl == nullptr || !ttl->is_uint64() || cache_scope == nullptr ||
      !cache_scope->is_string()) {
    return false;
  }
  const std::string parsed_scope = cache_scope->as<std::string>();
  if (parsed_scope != "public" && parsed_scope != "private") {
    return false;
  }
  ttl_ms = ttl->as<std::uint64_t>();
  scope = parsed_scope == "public" ? CacheScope::Public : CacheScope::Private;
  return true;
}

bool hasCompleteResultType(const jsoncons::json &value) {
  const jsoncons::json *type = findMember(value, kKeyResultType);
  return type != nullptr && type->is_string() &&
         type->as<std::string>() == kResultTypeComplete;
}

std::optional<std::string> nextCursor(const jsoncons::json &value,
                                      bool &valid) {
  return optionalString(value, "nextCursor", valid);
}

std::optional<PromptArgumentDefinition> promptArgumentFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *name = findMember(value, "name");
  if (name == nullptr || !name->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  PromptArgumentDefinition result;
  result.name = name->as<std::string>();
  result.title = optionalString(value, "title", valid);
  result.description = optionalString(value, "description", valid);
  if (const jsoncons::json *required = findMember(value, "required")) {
    if (!required->is_bool()) {
      return std::nullopt;
    }
    result.required = required->as<bool>();
  }
  return valid ? std::optional<PromptArgumentDefinition>(std::move(result))
               : std::nullopt;
}

std::optional<ToolDefinition> toolDefinitionFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *name = findMember(value, "name");
  const jsoncons::json *input_schema = findMember(value, "inputSchema");
  const jsoncons::json *input_type =
      input_schema == nullptr ? nullptr : findMember(*input_schema, "type");
  if (name == nullptr || !name->is_string() || input_schema == nullptr ||
      !input_schema->is_object() || input_type == nullptr ||
      !input_type->is_string() || input_type->as<std::string>() != "object") {
    return std::nullopt;
  }
  bool valid = true;
  ToolDefinition result;
  result.name = name->as<std::string>();
  result.title = optionalString(value, "title", valid);
  result.description = optionalString(value, "description", valid);
  result.inputSchema_jsonObj = jsonObjFromJson(*input_schema);
  if (const jsoncons::json *output_schema = findMember(value, "outputSchema")) {
    if (!output_schema->is_object()) {
      return std::nullopt;
    }
    result.outputSchema_jsonObj = jsonObjFromJson(*output_schema);
  }
  if (!parseIcons(value, result.icons)) {
    return std::nullopt;
  }
  if (const jsoncons::json *annotations = findMember(value, "annotations")) {
    const std::optional<ToolAnnotations> parsed =
        toolAnnotationsFromJson(*annotations);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.annotations = *parsed;
  }
  if (const jsoncons::json *execution = findMember(value, "execution")) {
    if (!execution->is_object()) {
      return std::nullopt;
    }
    const jsoncons::json *task_support = findMember(*execution, "taskSupport");
    if (task_support != nullptr) {
      if (!task_support->is_string()) {
        return std::nullopt;
      }
      result.taskSupport = parseTaskSupport(task_support->as<std::string>());
      if (!result.taskSupport.has_value()) {
        return std::nullopt;
      }
    }
  }
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<ToolDefinition>(std::move(result))
               : std::nullopt;
}

std::optional<ResourceDefinition> resourceDefinitionFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *uri = findMember(value, "uri");
  const jsoncons::json *name = findMember(value, "name");
  if (uri == nullptr || !uri->is_string() ||
      !isValidUri(uri->as<std::string>()) || name == nullptr ||
      !name->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  ResourceDefinition result;
  result.uri = uri->as<std::string>();
  result.name = name->as<std::string>();
  result.title = optionalString(value, "title", valid);
  result.description = optionalString(value, "description", valid);
  result.mimeType = optionalString(value, "mimeType", valid);
  if (!parseIcons(value, result.icons) ||
      !parseAnnotations(value, result.annotations)) {
    return std::nullopt;
  }
  if (const jsoncons::json *size = findMember(value, "size")) {
    if (!size->is_uint64()) {
      return std::nullopt;
    }
    result.size = size->as<std::uint64_t>();
  }
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<ResourceDefinition>(std::move(result))
               : std::nullopt;
}

std::optional<ResourceTemplateDefinition> resourceTemplateDefinitionFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *uri_template = findMember(value, "uriTemplate");
  const jsoncons::json *name = findMember(value, "name");
  if (uri_template == nullptr || !uri_template->is_string() ||
      !isValidUriTemplate(uri_template->as<std::string>()) || name == nullptr ||
      !name->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  ResourceTemplateDefinition result;
  result.uriTemplate = uri_template->as<std::string>();
  result.name = name->as<std::string>();
  result.title = optionalString(value, "title", valid);
  result.description = optionalString(value, "description", valid);
  result.mimeType = optionalString(value, "mimeType", valid);
  if (!parseIcons(value, result.icons) ||
      !parseAnnotations(value, result.annotations)) {
    return std::nullopt;
  }
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<ResourceTemplateDefinition>(std::move(result))
               : std::nullopt;
}

std::optional<PromptDefinition> promptDefinitionFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *name = findMember(value, "name");
  if (name == nullptr || !name->is_string()) {
    return std::nullopt;
  }
  bool valid = true;
  PromptDefinition result;
  result.name = name->as<std::string>();
  result.title = optionalString(value, "title", valid);
  result.description = optionalString(value, "description", valid);
  if (!parseIcons(value, result.icons)) {
    return std::nullopt;
  }
  if (const jsoncons::json *arguments = findMember(value, "arguments")) {
    if (!arguments->is_array()) {
      return std::nullopt;
    }
    for (const jsoncons::json &argument : arguments->array_range()) {
      const std::optional<PromptArgumentDefinition> parsed =
          promptArgumentFromJson(argument);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      result.arguments.push_back(*parsed);
    }
  }
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<PromptDefinition>(std::move(result))
               : std::nullopt;
}

std::optional<TaskStatus> taskStatusFromString(const std::string &status) {
  if (status == "working") {
    return TaskStatus::Working;
  }
  if (status == "input_required") {
    return TaskStatus::InputRequired;
  }
  if (status == "completed") {
    return TaskStatus::Completed;
  }
  if (status == "failed") {
    return TaskStatus::Failed;
  }
  if (status == "cancelled") {
    return TaskStatus::Cancelled;
  }
  return std::nullopt;
}

bool parseInputRequests(const jsoncons::json &value,
                        std::map<std::string, InputRequest> &requests) {
  if (!value.is_object()) {
    return false;
  }
  for (const auto &member : value.object_range()) {
    const std::optional<InputRequest> request =
        inputRequestFromJson(member.value());
    if (member.key().empty() || !request.has_value()) {
      return false;
    }
    requests.emplace(std::string(member.key()), *request);
  }
  return true;
}

bool appendAdditionalValues(
    jsoncons::json &target,
    const std::map<std::string, std::string> &values_jsonval,
    const std::set<std::string> &blocked) {
  for (const auto &entry : values_jsonval) {
    if (blocked.find(entry.first) != blocked.end()) {
      return false;
    }
    const std::optional<jsoncons::json> parsed = jsonValToJson(entry.second);
    if (!parsed.has_value()) {
      return false;
    }
    target[entry.first] = *parsed;
  }
  return true;
}

bool isCompleteResult(const jsoncons::json &value) {
  if (!value.is_object() || !hasCompleteResultType(value)) {
    return false;
  }
  bool valid = true;
  (void)optionalMeta(value, valid);
  return valid;
}

bool isTaskResult(const jsoncons::json &value) {
  const jsoncons::json *type = findMember(value, kKeyResultType);
  return value.is_object() && type != nullptr && type->is_string() &&
         type->as<std::string>() == kResultTypeTask &&
         taskFromJson(value).has_value();
}

bool isSubscriptionResult(const jsoncons::json &value) {
  if (!isCompleteResult(value)) {
    return false;
  }
  const jsoncons::json *meta = findMember(value, kKeyMeta);
  const jsoncons::json *subscription_id =
      meta == nullptr ? nullptr : findMember(*meta, kMetaSubscriptionId);
  return meta != nullptr && meta->is_object() && subscription_id != nullptr &&
         requestIdFromJson(*subscription_id).has_value();
}

bool hasValidNotificationMeta(const jsoncons::json &params) {
  if (!params.is_object()) {
    return false;
  }
  bool valid = true;
  (void)optionalMeta(params, valid);
  if (!valid) {
    return false;
  }
  const jsoncons::json *meta = findMember(params, kKeyMeta);
  const jsoncons::json *subscription_id =
      meta == nullptr ? nullptr : findMember(*meta, kMetaSubscriptionId);
  return subscription_id == nullptr ||
         requestIdFromJson(*subscription_id).has_value();
}

bool isListChangedNotification(const jsoncons::json &params) {
  return hasValidNotificationMeta(params);
}

bool isResourceUpdatedNotification(const jsoncons::json &params) {
  const jsoncons::json *uri = findMember(params, "uri");
  return hasValidNotificationMeta(params) && uri != nullptr &&
         uri->is_string() && isValidUri(uri->as<std::string>());
}

bool isSubscriptionAcknowledgement(const jsoncons::json &params) {
  if (!hasValidNotificationMeta(params)) {
    return false;
  }
  const jsoncons::json *notifications = findMember(params, "notifications");
  const jsoncons::json *meta = findMember(params, kKeyMeta);
  const jsoncons::json *subscription_id =
      meta == nullptr ? nullptr : findMember(*meta, kMetaSubscriptionId);
  return notifications != nullptr &&
         subscriptionFilterFromJson(*notifications).has_value() &&
         subscription_id != nullptr;
}

bool isCancellationNotification(const jsoncons::json &params) {
  if (!hasValidNotificationMeta(params)) {
    return false;
  }
  const jsoncons::json *request_id = findMember(params, "requestId");
  const jsoncons::json *reason = findMember(params, "reason");
  return request_id != nullptr && requestIdFromJson(*request_id).has_value() &&
         (reason == nullptr || reason->is_string());
}

}  // namespace

std::optional<CompletionResult> completionResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() || !hasCompleteResultType(value)) {
    return std::nullopt;
  }
  const jsoncons::json *completion = findMember(value, "completion");
  const jsoncons::json *values =
      completion == nullptr ? nullptr : findMember(*completion, "values");
  if (completion == nullptr || !completion->is_object() || values == nullptr ||
      !values->is_array() || values->size() > kMaxCompletionValues) {
    return std::nullopt;
  }
  CompletionResult result;
  for (const jsoncons::json &entry : values->array_range()) {
    if (!entry.is_string()) {
      return std::nullopt;
    }
    result.values.push_back(entry.as<std::string>());
  }
  if (const jsoncons::json *total = findMember(*completion, "total")) {
    std::optional<std::int64_t> parsed_total;
    if (total->is_int64() && total->as<std::int64_t>() >= 0) {
      parsed_total = total->as<std::int64_t>();
    } else if (total->is_uint64() &&
               total->as<std::uint64_t>() <=
                   static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max())) {
      parsed_total = static_cast<std::int64_t>(total->as<std::uint64_t>());
    }
    if (!parsed_total.has_value() ||
        *parsed_total < static_cast<std::int64_t>(result.values.size())) {
      return std::nullopt;
    }
    result.total = *parsed_total;
  }
  if (const jsoncons::json *has_more = findMember(*completion, "hasMore")) {
    if (!has_more->is_bool()) {
      return std::nullopt;
    }
    result.hasMore = has_more->as<bool>();
  }
  bool valid = true;
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<CompletionResult>(std::move(result))
               : std::nullopt;
}

std::optional<jsoncons::json> completionReferenceToJson(
    const CompletionReference &reference) {
  if (reference.value.empty()) {
    return std::nullopt;
  }
  jsoncons::json result(jsoncons::json_object_arg);
  result["type"] = toString(reference.kind);
  if (reference.kind == CompletionRefKind::Prompt) {
    result["name"] = reference.value;
  } else if (reference.kind == CompletionRefKind::Resource &&
             isValidUriTemplate(reference.value)) {
    result["uri"] = reference.value;
  } else {
    return std::nullopt;
  }
  return result;
}

std::optional<jsoncons::json> subscriptionFilterToJson(
    const SubscriptionFilter &filter) {
  jsoncons::json result(jsoncons::json_object_arg);
  if (filter.toolsListChanged.has_value()) {
    result["toolsListChanged"] = *filter.toolsListChanged;
  }
  if (filter.promptsListChanged.has_value()) {
    result["promptsListChanged"] = *filter.promptsListChanged;
  }
  if (filter.resourcesListChanged.has_value()) {
    result["resourcesListChanged"] = *filter.resourcesListChanged;
  }
  if (!filter.resourceSubscriptions.empty()) {
    result["resourceSubscriptions"] = filter.resourceSubscriptions;
  }
  if (!filter.taskIds.empty()) {
    result["taskIds"] = filter.taskIds;
  }
  const std::set<std::string> blocked = {
      "toolsListChanged", "promptsListChanged", "resourcesListChanged",
      "resourceSubscriptions", "taskIds"};
  if (!appendAdditionalValues(result, filter.additional_jsonval, blocked)) {
    return std::nullopt;
  }
  return result;
}

std::optional<SubscriptionFilter> subscriptionFilterFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  SubscriptionFilter result;
  const std::set<std::string> known = {"toolsListChanged", "promptsListChanged",
                                       "resourcesListChanged",
                                       "resourceSubscriptions", "taskIds"};
  for (const char *key :
       {"toolsListChanged", "promptsListChanged", "resourcesListChanged"}) {
    if (const jsoncons::json *flag = findMember(value, key)) {
      if (!flag->is_bool()) {
        return std::nullopt;
      }
      if (std::string(key) == "toolsListChanged") {
        result.toolsListChanged = flag->as<bool>();
      } else if (std::string(key) == "promptsListChanged") {
        result.promptsListChanged = flag->as<bool>();
      } else {
        result.resourcesListChanged = flag->as<bool>();
      }
    }
  }
  for (const char *key : {"resourceSubscriptions", "taskIds"}) {
    if (const jsoncons::json *array = findMember(value, key)) {
      if (!array->is_array()) {
        return std::nullopt;
      }
      std::vector<std::string> *target = std::string(key) == "taskIds"
                                             ? &result.taskIds
                                             : &result.resourceSubscriptions;
      for (const jsoncons::json &entry : array->array_range()) {
        if (!entry.is_string()) {
          return std::nullopt;
        }
        target->push_back(entry.as<std::string>());
      }
    }
  }
  for (const auto &member : value.object_range()) {
    if (known.find(std::string(member.key())) == known.end()) {
      result.additional_jsonval.emplace(std::string(member.key()),
                                        jsonValFromJson(member.value()));
    }
  }
  return result;
}

std::optional<JsonRpcError> jsonRpcErrorFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *code = findMember(value, kKeyCode);
  const jsoncons::json *message = findMember(value, kKeyMessage);
  if (code == nullptr || message == nullptr || !message->is_string()) {
    return std::nullopt;
  }
  std::optional<std::int64_t> parsed_code;
  if (code->is_int64()) {
    parsed_code = code->as<std::int64_t>();
  } else if (code->is_uint64() &&
             code->as<std::uint64_t>() <=
                 static_cast<std::uint64_t>(
                     std::numeric_limits<std::int32_t>::max())) {
    parsed_code = static_cast<std::int64_t>(code->as<std::uint64_t>());
  }
  if (!parsed_code.has_value()) {
    return std::nullopt;
  }
  if (*parsed_code < std::numeric_limits<std::int32_t>::min() ||
      *parsed_code > std::numeric_limits<std::int32_t>::max()) {
    return std::nullopt;
  }
  JsonRpcError result;
  result.code = static_cast<std::int32_t>(*parsed_code);
  result.message = message->as<std::string>();
  if (const jsoncons::json *data = findMember(value, kKeyData)) {
    result.data_jsonval = jsonValFromJson(*data);
  }
  return result;
}

std::optional<DiscoveryResult> discoveryResultFromJson(
    const jsoncons::json &value) {
  if (!value.is_object() || !hasCompleteResultType(value)) {
    return std::nullopt;
  }
  const jsoncons::json *versions = findMember(value, "supportedVersions");
  const jsoncons::json *capabilities = findMember(value, "capabilities");
  if (versions == nullptr || !versions->is_array() || capabilities == nullptr) {
    return std::nullopt;
  }
  DiscoveryResult result;
  for (const jsoncons::json &version : versions->array_range()) {
    if (!version.is_string()) {
      return std::nullopt;
    }
    result.supportedVersions.push_back(version.as<std::string>());
  }
  const std::optional<ServerCapabilities> parsed_capabilities =
      serverCapabilitiesFromJson(*capabilities);
  if (!parsed_capabilities.has_value() ||
      !parseCacheFields(value, result.ttlMs, result.cacheScope)) {
    return std::nullopt;
  }
  result.capabilities = *parsed_capabilities;
  bool valid = true;
  result.instructions = optionalString(value, "instructions", valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  if (const jsoncons::json *meta = findMember(value, kKeyMeta)) {
    if (const jsoncons::json *server_info =
            findMember(*meta, kMetaServerInfo)) {
      result.serverInfo = implementationFromJson(*server_info);
      if (!result.serverInfo.has_value()) {
        return std::nullopt;
      }
    }
  }
  return valid ? std::optional<DiscoveryResult>(std::move(result))
               : std::nullopt;
}

std::optional<ListToolsResult> listToolsResultFromJson(
    const jsoncons::json &value) {
  const jsoncons::json *tools = findMember(value, "tools");
  if (!value.is_object() || !hasCompleteResultType(value) || tools == nullptr ||
      !tools->is_array()) {
    return std::nullopt;
  }
  ListToolsResult result;
  if (!parseCacheFields(value, result.ttlMs, result.cacheScope)) {
    return std::nullopt;
  }
  bool valid = true;
  result.nextCursor = nextCursor(value, valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  for (const jsoncons::json &tool : tools->array_range()) {
    const std::optional<ToolDefinition> parsed = toolDefinitionFromJson(tool);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.tools.push_back(*parsed);
  }
  return valid ? std::optional<ListToolsResult>(std::move(result))
               : std::nullopt;
}

std::optional<ListResourcesResult> listResourcesResultFromJson(
    const jsoncons::json &value) {
  const jsoncons::json *resources = findMember(value, "resources");
  if (!value.is_object() || !hasCompleteResultType(value) ||
      resources == nullptr || !resources->is_array()) {
    return std::nullopt;
  }
  ListResourcesResult result;
  if (!parseCacheFields(value, result.ttlMs, result.cacheScope)) {
    return std::nullopt;
  }
  bool valid = true;
  result.nextCursor = nextCursor(value, valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  for (const jsoncons::json &resource : resources->array_range()) {
    const std::optional<ResourceDefinition> parsed =
        resourceDefinitionFromJson(resource);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.resources.push_back(*parsed);
  }
  return valid ? std::optional<ListResourcesResult>(std::move(result))
               : std::nullopt;
}

std::optional<ListResourceTemplatesResult> listResourceTemplatesResultFromJson(
    const jsoncons::json &value) {
  const jsoncons::json *templates = findMember(value, "resourceTemplates");
  if (!value.is_object() || !hasCompleteResultType(value) ||
      templates == nullptr || !templates->is_array()) {
    return std::nullopt;
  }
  ListResourceTemplatesResult result;
  if (!parseCacheFields(value, result.ttlMs, result.cacheScope)) {
    return std::nullopt;
  }
  bool valid = true;
  result.nextCursor = nextCursor(value, valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  for (const jsoncons::json &resource_template : templates->array_range()) {
    const std::optional<ResourceTemplateDefinition> parsed =
        resourceTemplateDefinitionFromJson(resource_template);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.resourceTemplates.push_back(*parsed);
  }
  return valid ? std::optional<ListResourceTemplatesResult>(std::move(result))
               : std::nullopt;
}

std::optional<ListPromptsResult> listPromptsResultFromJson(
    const jsoncons::json &value) {
  const jsoncons::json *prompts = findMember(value, "prompts");
  if (!value.is_object() || !hasCompleteResultType(value) ||
      prompts == nullptr || !prompts->is_array()) {
    return std::nullopt;
  }
  ListPromptsResult result;
  if (!parseCacheFields(value, result.ttlMs, result.cacheScope)) {
    return std::nullopt;
  }
  bool valid = true;
  result.nextCursor = nextCursor(value, valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  for (const jsoncons::json &prompt : prompts->array_range()) {
    const std::optional<PromptDefinition> parsed =
        promptDefinitionFromJson(prompt);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    result.prompts.push_back(*parsed);
  }
  return valid ? std::optional<ListPromptsResult>(std::move(result))
               : std::nullopt;
}

std::optional<Task> taskFromJson(const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *task_id = findMember(value, "taskId");
  const jsoncons::json *status = findMember(value, "status");
  const jsoncons::json *created_at = findMember(value, "createdAt");
  const jsoncons::json *updated_at = findMember(value, "lastUpdatedAt");
  const jsoncons::json *ttl = findMember(value, "ttlMs");
  if (task_id == nullptr || !task_id->is_string() || status == nullptr ||
      !status->is_string() || created_at == nullptr ||
      !created_at->is_string() || updated_at == nullptr ||
      !updated_at->is_string() || ttl == nullptr ||
      (!ttl->is_null() && !ttl->is_uint64())) {
    return std::nullopt;
  }
  const std::optional<TaskStatus> parsed_status =
      taskStatusFromString(status->as<std::string>());
  if (!parsed_status.has_value()) {
    return std::nullopt;
  }
  bool valid = true;
  Task result;
  result.taskId = task_id->as<std::string>();
  result.status = *parsed_status;
  result.statusMessage = optionalString(value, "statusMessage", valid);
  result.createdAt = created_at->as<std::string>();
  result.lastUpdatedAt = updated_at->as<std::string>();
  if (ttl->is_uint64()) {
    result.ttlMs = ttl->as<std::uint64_t>();
  }
  if (const jsoncons::json *poll = findMember(value, "pollIntervalMs")) {
    if (!poll->is_uint64()) {
      return std::nullopt;
    }
    result.pollIntervalMs = poll->as<std::uint64_t>();
  }
  if (const jsoncons::json *requests = findMember(value, kKeyInputRequests)) {
    if (!parseInputRequests(*requests, result.inputRequests)) {
      return std::nullopt;
    }
  }
  if (const jsoncons::json *task_result = findMember(value, kKeyResult)) {
    if (!task_result->is_object()) {
      return std::nullopt;
    }
    result.result_jsonObj = jsonObjFromJson(*task_result);
  }
  if (const jsoncons::json *error = findMember(value, kKeyError)) {
    result.error = jsonRpcErrorFromJson(*error);
    if (!result.error.has_value()) {
      return std::nullopt;
    }
  }
  result.meta_jsonObj = optionalMeta(value, valid);
  if ((result.status == TaskStatus::InputRequired &&
       result.inputRequests.empty()) ||
      (result.status == TaskStatus::Completed &&
       !result.result_jsonObj.has_value()) ||
      (result.status == TaskStatus::Failed && !result.error.has_value())) {
    return std::nullopt;
  }
  return valid ? std::optional<Task>(std::move(result)) : std::nullopt;
}

std::optional<ProgressNotification> progressNotificationFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *token = findMember(value, kKeyProgressToken);
  const jsoncons::json *progress = findMember(value, "progress");
  if (token == nullptr || progress == nullptr || !progress->is_number()) {
    return std::nullopt;
  }
  const std::optional<ProgressToken> parsed_token =
      progressTokenFromJson(*token);
  const double parsed_progress = progress->as<double>();
  if (!parsed_token.has_value() || !std::isfinite(parsed_progress)) {
    return std::nullopt;
  }
  bool valid = true;
  ProgressNotification result;
  result.token = *parsed_token;
  result.progress = parsed_progress;
  if (const jsoncons::json *total = findMember(value, "total")) {
    if (!total->is_number() || !std::isfinite(total->as<double>())) {
      return std::nullopt;
    }
    result.total = total->as<double>();
  }
  result.message = optionalString(value, "message", valid);
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<ProgressNotification>(std::move(result))
               : std::nullopt;
}

std::optional<LogMessageNotification> logMessageNotificationFromJson(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *level = findMember(value, "level");
  const jsoncons::json *data = findMember(value, kKeyData);
  if (level == nullptr || !level->is_string() || data == nullptr ||
      !isValidLogLevel(level->as<std::string>())) {
    return std::nullopt;
  }
  bool valid = true;
  LogMessageNotification result;
  result.level = parseLogLevel(level->as<std::string>());
  result.logger = optionalString(value, "logger", valid);
  result.data_jsonval = jsonValFromJson(*data);
  result.meta_jsonObj = optionalMeta(value, valid);
  return valid ? std::optional<LogMessageNotification>(std::move(result))
               : std::nullopt;
}

bool isValidClientResult(const std::string &method,
                         const jsoncons::json &value) {
  if (method == toString(MethodNames::ServerDiscover)) {
    return discoveryResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::ToolsList)) {
    return listToolsResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::ToolsCall)) {
    return callToolResultFromJson(value).has_value() || isTaskResult(value);
  }
  if (method == toString(MethodNames::ResourcesList)) {
    return listResourcesResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::ResourcesTemplatesList)) {
    return listResourceTemplatesResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::ResourcesRead)) {
    return readResourceResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::PromptsList)) {
    return listPromptsResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::PromptsGet)) {
    return getPromptResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::CompletionComplete)) {
    return completionResultFromJson(value).has_value();
  }
  if (method == toString(MethodNames::TasksGet)) {
    return isCompleteResult(value) && taskFromJson(value).has_value();
  }
  if (method == toString(MethodNames::TasksUpdate) ||
      method == toString(MethodNames::TasksCancel)) {
    return isCompleteResult(value);
  }
  if (method == toString(MethodNames::SubscriptionsListen)) {
    return isSubscriptionResult(value);
  }
  return true;
}

bool isValidClientNotification(const std::string &method,
                               const jsoncons::json &params) {
  if (method == toString(MethodNames::NotificationsProgress)) {
    return hasValidNotificationMeta(params) &&
           progressNotificationFromJson(params).has_value();
  }
  if (method == toString(MethodNames::NotificationsMessage)) {
    return hasValidNotificationMeta(params) &&
           logMessageNotificationFromJson(params).has_value();
  }
  if (method == toString(MethodNames::NotificationsResourcesUpdated)) {
    return isResourceUpdatedNotification(params);
  }
  if (method == toString(MethodNames::NotificationsTasks)) {
    return hasValidNotificationMeta(params) && taskFromJson(params).has_value();
  }
  if (method == toString(MethodNames::NotificationsSubscriptionsAcknowledged)) {
    return isSubscriptionAcknowledgement(params);
  }
  if (method == toString(MethodNames::NotificationsCancelled)) {
    return isCancellationNotification(params);
  }
  if (method == toString(MethodNames::NotificationsToolsListChanged) ||
      method == toString(MethodNames::NotificationsPromptsListChanged) ||
      method == toString(MethodNames::NotificationsResourcesListChanged)) {
    return isListChangedNotification(params);
  }
  return true;
}

}  // namespace CppMcp
