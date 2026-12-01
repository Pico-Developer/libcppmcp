// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"
#include "common/MRTR.h"

#include <jsoncons/json.hpp>
#include <optional>

namespace CppMcp {

std::optional<jsoncons::json> jsonValToJson(const std::string &value_jsonval);
std::optional<jsoncons::json> jsonObjToJson(const std::string &value_jsonObj);
std::string jsonValFromJson(const jsoncons::json &value);
std::string jsonObjFromJson(const jsoncons::json &value);

jsoncons::json requestIdToJson(const RequestId &id);
std::optional<RequestId> requestIdFromJson(const jsoncons::json &value);
jsoncons::json progressTokenToJson(const ProgressToken &token);
std::optional<ProgressToken> progressTokenFromJson(const jsoncons::json &value);

std::optional<jsoncons::json> annotationsToJson(const Annotations &annotations);
std::optional<Annotations> annotationsFromJson(const jsoncons::json &value);
std::optional<jsoncons::json> iconToJson(const Icon &icon);
std::optional<Icon> iconFromJson(const jsoncons::json &value);
std::optional<jsoncons::json> implementationToJson(
    const Implementation &implementation);
std::optional<Implementation> implementationFromJson(
    const jsoncons::json &value);

std::optional<jsoncons::json> clientCapabilitiesToJson(
    const ClientCapabilities &capabilities);
std::optional<ClientCapabilities> clientCapabilitiesFromJson(
    const jsoncons::json &value);
std::optional<jsoncons::json> serverCapabilitiesToJson(
    const ServerCapabilities &capabilities);
std::optional<ServerCapabilities> serverCapabilitiesFromJson(
    const jsoncons::json &value);

std::optional<jsoncons::json> inputRequiredResultToJson(
    const InputRequiredResult &result, const ClientCapabilities &capabilities);
std::optional<jsoncons::json> inputRequestToJson(const InputRequest &request);
std::optional<InputRequest> inputRequestFromJson(const jsoncons::json &value,
                                                 bool allow_custom = true);
std::optional<jsoncons::json> inputResponseToJson(
    const InputResponse &response);
std::optional<InputResponse> inputResponseFromJson(const InputRequest &request,
                                                   const jsoncons::json &value);
std::optional<jsoncons::json> createMessageResultToJson(
    const CreateMessageResult &result);
std::optional<CreateMessageResult> createMessageResultFromJson(
    const jsoncons::json &value);
std::optional<jsoncons::json> elicitResultToJson(const ElicitResult &result);
std::optional<ElicitResult> elicitResultFromJson(const ElicitRequest &request,
                                                 const jsoncons::json &value);
std::optional<jsoncons::json> listRootsResultToJson(
    const ListRootsResult &result);
std::optional<ListRootsResult> listRootsResultFromJson(
    const jsoncons::json &value);
std::optional<jsoncons::json> completionResultToJson(
    const CompletionResult &result);
std::optional<CompletionResult> completionResultFromJson(
    const jsoncons::json &value);

std::optional<jsoncons::json> completionReferenceToJson(
    const CompletionReference &reference);
std::optional<jsoncons::json> subscriptionFilterToJson(
    const SubscriptionFilter &filter);
std::optional<SubscriptionFilter> subscriptionFilterFromJson(
    const jsoncons::json &value);

std::optional<JsonRpcError> jsonRpcErrorFromJson(const jsoncons::json &value);
std::optional<DiscoveryResult> discoveryResultFromJson(
    const jsoncons::json &value);
std::optional<ListToolsResult> listToolsResultFromJson(
    const jsoncons::json &value);
std::optional<ListResourcesResult> listResourcesResultFromJson(
    const jsoncons::json &value);
std::optional<ListResourceTemplatesResult> listResourceTemplatesResultFromJson(
    const jsoncons::json &value);
std::optional<ListPromptsResult> listPromptsResultFromJson(
    const jsoncons::json &value);
std::optional<Task> taskFromJson(const jsoncons::json &value);
std::optional<ProgressNotification> progressNotificationFromJson(
    const jsoncons::json &value);
std::optional<LogMessageNotification> logMessageNotificationFromJson(
    const jsoncons::json &value);
bool isValidClientResult(const std::string &method,
                         const jsoncons::json &value);
bool isValidClientNotification(const std::string &method,
                               const jsoncons::json &params);

std::optional<jsoncons::json> contentBlockToJson(const ContentBlock &content);
std::optional<ContentBlock> contentBlockFromJson(const jsoncons::json &value);
std::optional<jsoncons::json> resourceContentsToJson(
    const ResourceContents &contents);
std::optional<ResourceContents> resourceContentsFromJson(
    const jsoncons::json &value);

std::optional<jsoncons::json> callToolResultToJson(
    const CallToolResult &result);
std::optional<CallToolResult> callToolResultFromJson(
    const jsoncons::json &value);
std::optional<jsoncons::json> getPromptResultToJson(
    const GetPromptResult &result);
std::optional<GetPromptResult> getPromptResultFromJson(
    const jsoncons::json &value);
std::optional<jsoncons::json> readResourceResultToJson(
    const ReadResourceResult &result);
std::optional<ReadResourceResult> readResourceResultFromJson(
    const jsoncons::json &value);

}  // namespace CppMcp
