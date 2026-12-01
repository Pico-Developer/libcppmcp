// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/ClientEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

bool ClientEventHelper::isTerminal(const ClientEvent &event) {
  return event.type == ClientEventType::RequestCompleted ||
         event.type == ClientEventType::RequestFailed ||
         event.type == ClientEventType::RequestTimedOut ||
         event.type == ClientEventType::RequestCancelled ||
         event.type == ClientEventType::Discovery;
}

bool ClientEventHelper::isSuccess(const ClientEvent &event) {
  return event.type == ClientEventType::RequestCompleted ||
         event.type == ClientEventType::Discovery;
}

bool ClientEventHelper::isFailure(const ClientEvent &event) {
  return event.type == ClientEventType::RequestFailed ||
         event.type == ClientEventType::RequestTimedOut ||
         event.type == ClientEventType::RequestCancelled;
}

std::optional<std::string> ClientEventHelper::responseJsonObj(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  if (!data.has_value() || !data->is_object()) {
    return std::nullopt;
  }
  if (CppMcp::findMember(*data, CppMcp::kKeyResult) == nullptr &&
      CppMcp::findMember(*data, CppMcp::kKeyError) == nullptr) {
    return std::nullopt;
  }
  return CppMcp::jsonObjFromJson(*data);
}

std::optional<std::string> ClientEventHelper::resultJsonObj(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> parsed =
      EventExtraction::responseResult(event);
  return parsed.has_value()
             ? std::optional<std::string>(CppMcp::jsonObjFromJson(*parsed))
             : std::nullopt;
}

std::optional<CppMcp::JsonRpcError> ClientEventHelper::error(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  if (!data.has_value() || !data->is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *error =
      EventExtraction::objectMember(*data, CppMcp::kKeyError);
  return error == nullptr ? std::nullopt : CppMcp::jsonRpcErrorFromJson(*error);
}

std::optional<std::int64_t> ClientEventHelper::errorCode(
    const ClientEvent &event) {
  const std::optional<CppMcp::JsonRpcError> parsed = error(event);
  return parsed.has_value() ? std::optional<std::int64_t>(parsed->code)
                            : std::nullopt;
}

std::optional<std::string> ClientEventHelper::errorMessage(
    const ClientEvent &event) {
  const std::optional<CppMcp::JsonRpcError> parsed_error = error(event);
  if (parsed_error.has_value()) {
    return parsed_error->message;
  }
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  if (data.has_value() && data->is_object()) {
    return EventExtraction::stringMember(*data, CppMcp::kKeyMessage);
  }
  return std::nullopt;
}

std::optional<std::string> ClientEventHelper::resultType(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> result_object =
      EventExtraction::responseResult(event);
  return result_object.has_value() ? EventExtraction::stringMember(
                                         *result_object, CppMcp::kKeyResultType)
                                   : std::nullopt;
}

std::optional<std::string> ClientEventHelper::nextCursor(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> result_object =
      EventExtraction::responseResult(event);
  return result_object.has_value() ? EventExtraction::stringMember(
                                         *result_object, CppMcp::kKeyNextCursor)
                                   : std::nullopt;
}

std::optional<std::int64_t> ClientEventHelper::ttlMs(const ClientEvent &event) {
  const std::optional<jsoncons::json> result_object =
      EventExtraction::responseResult(event);
  if (!result_object.has_value()) {
    return std::nullopt;
  }
  const std::optional<std::int64_t> value =
      EventExtraction::integerMember(*result_object, "ttlMs");
  return value.has_value() && *value >= 0 ? value : std::nullopt;
}

std::optional<std::string> ClientEventHelper::cacheScope(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> result_object =
      EventExtraction::responseResult(event);
  if (!result_object.has_value()) {
    return std::nullopt;
  }
  const std::optional<std::string> value =
      EventExtraction::stringMember(*result_object, "cacheScope");
  return value.has_value() && (*value == "public" || *value == "private")
             ? value
             : std::nullopt;
}

}  // namespace CppMcpClient
