// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/InputRequestEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

bool InputRequestEventHelper::matches(const ClientEvent &event) {
  return event.type == ClientEventType::SamplingRequest ||
         event.type == ClientEventType::ElicitationRequest ||
         event.type == ClientEventType::RootsRequest ||
         event.type == ClientEventType::CustomRequest;
}

std::optional<std::string> InputRequestEventHelper::key(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  return matches(event) && data.has_value() && data->is_object()
             ? EventExtraction::stringMember(*data, "key")
             : std::nullopt;
}

std::optional<std::string> InputRequestEventHelper::requestJsonObj(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  const jsoncons::json *request =
      matches(event) && data.has_value() && data->is_object()
          ? EventExtraction::objectMember(*data, "request")
          : nullptr;
  return request == nullptr
             ? std::nullopt
             : std::optional<std::string>(CppMcp::jsonObjFromJson(*request));
}

std::optional<std::string> InputRequestEventHelper::paramsJsonObj(
    const ClientEvent &event) {
  const std::optional<std::string> request_jsonObj = requestJsonObj(event);
  if (!request_jsonObj.has_value()) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonObjToJson(*request_jsonObj);
  const jsoncons::json *params =
      parsed.has_value()
          ? EventExtraction::objectMember(*parsed, CppMcp::kKeyParams)
          : nullptr;
  return params == nullptr
             ? std::nullopt
             : std::optional<std::string>(CppMcp::jsonObjFromJson(*params));
}

std::optional<CppMcp::InputRequest> InputRequestEventHelper::inputRequest(
    const ClientEvent &event) {
  const std::optional<std::string> request_jsonObj = requestJsonObj(event);
  if (!request_jsonObj.has_value()) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonObjToJson(*request_jsonObj);
  return parsed.has_value() ? CppMcp::inputRequestFromJson(*parsed)
                            : std::nullopt;
}

std::optional<CppMcp::CreateMessageRequest> InputRequestEventHelper::sampling(
    const ClientEvent &event) {
  const std::optional<CppMcp::InputRequest> parsed = inputRequest(event);
  return event.type == ClientEventType::SamplingRequest && parsed.has_value() &&
                 std::holds_alternative<CppMcp::CreateMessageRequest>(
                     parsed->value)
             ? std::optional<CppMcp::CreateMessageRequest>(
                   std::get<CppMcp::CreateMessageRequest>(parsed->value))
             : std::nullopt;
}

std::optional<CppMcp::ElicitRequest> InputRequestEventHelper::elicitation(
    const ClientEvent &event) {
  const std::optional<CppMcp::InputRequest> parsed = inputRequest(event);
  return event.type == ClientEventType::ElicitationRequest &&
                 parsed.has_value() &&
                 std::holds_alternative<CppMcp::ElicitRequest>(parsed->value)
             ? std::optional<CppMcp::ElicitRequest>(
                   std::get<CppMcp::ElicitRequest>(parsed->value))
             : std::nullopt;
}

std::optional<CppMcp::ListRootsRequest> InputRequestEventHelper::roots(
    const ClientEvent &event) {
  const std::optional<CppMcp::InputRequest> parsed = inputRequest(event);
  return event.type == ClientEventType::RootsRequest && parsed.has_value() &&
                 std::holds_alternative<CppMcp::ListRootsRequest>(parsed->value)
             ? std::optional<CppMcp::ListRootsRequest>(
                   std::get<CppMcp::ListRootsRequest>(parsed->value))
             : std::nullopt;
}

std::optional<CppMcp::CustomInputRequest> InputRequestEventHelper::custom(
    const ClientEvent &event) {
  const std::optional<CppMcp::InputRequest> parsed = inputRequest(event);
  return event.type == ClientEventType::CustomRequest && parsed.has_value() &&
                 std::holds_alternative<CppMcp::CustomInputRequest>(
                     parsed->value)
             ? std::optional<CppMcp::CustomInputRequest>(
                   std::get<CppMcp::CustomInputRequest>(parsed->value))
             : std::nullopt;
}

std::optional<std::string> InputRequestEventHelper::requestState(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> data = EventExtraction::eventData(event);
  return matches(event) && data.has_value() && data->is_object()
             ? EventExtraction::stringMember(*data, CppMcp::kKeyRequestState)
             : std::nullopt;
}

bool InputRequestEventHelper::isCustom(const ClientEvent &event) {
  return event.type == ClientEventType::CustomRequest;
}

}  // namespace CppMcpClient
