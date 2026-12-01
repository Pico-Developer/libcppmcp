// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/TasksEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

namespace CppMcpClient {

bool TasksEventHelper::isTaskCreated(const ClientEvent &event) {
  const std::optional<jsoncons::json> value =
      EventExtraction::responseResult(event);
  if (event.type != ClientEventType::RequestCompleted || !value.has_value()) {
    return false;
  }
  const std::optional<std::string> result_type =
      EventExtraction::stringMember(*value, CppMcp::kKeyResultType);
  return result_type.has_value() && *result_type == CppMcp::kResultTypeTask &&
         EventExtraction::stringMember(*value, "taskId").has_value();
}

std::optional<CppMcp::Task> TasksEventHelper::task(const ClientEvent &event) {
  if (event.type == ClientEventType::TaskUpdated) {
    const std::optional<jsoncons::json> data =
        EventExtraction::eventData(event);
    return data.has_value() ? CppMcp::taskFromJson(*data) : std::nullopt;
  }
  const std::optional<jsoncons::json> value =
      EventExtraction::responseResult(event);
  if (!value.has_value()) {
    return std::nullopt;
  }
  if (isTaskCreated(event) ||
      event.method == CppMcp::toString(CppMcp::MethodNames::TasksGet)) {
    return CppMcp::taskFromJson(*value);
  }
  return std::nullopt;
}

std::optional<std::string> TasksEventHelper::taskId(const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  return value.has_value() ? std::optional<std::string>(value->taskId)
                           : std::nullopt;
}

std::optional<std::string> TasksEventHelper::status(const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  if (!value.has_value()) {
    return std::nullopt;
  }
  switch (value->status) {
    case CppMcp::TaskStatus::Working:
      return "working";
    case CppMcp::TaskStatus::InputRequired:
      return "input_required";
    case CppMcp::TaskStatus::Completed:
      return "completed";
    case CppMcp::TaskStatus::Failed:
      return "failed";
    case CppMcp::TaskStatus::Cancelled:
      return "cancelled";
  }
  return std::nullopt;
}

std::optional<std::string> TasksEventHelper::statusMessage(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  return value.has_value() ? value->statusMessage : std::nullopt;
}

std::optional<std::int64_t> TasksEventHelper::pollIntervalMs(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  if (!value.has_value() || !value->pollIntervalMs.has_value() ||
      *value->pollIntervalMs > static_cast<std::uint64_t>(
                                   std::numeric_limits<std::int64_t>::max())) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>(*value->pollIntervalMs);
}

std::map<std::string, CppMcp::InputRequest> TasksEventHelper::inputRequests(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  return value.has_value() ? value->inputRequests
                           : std::map<std::string, CppMcp::InputRequest>();
}

std::optional<std::string> TasksEventHelper::taskResultJsonObj(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  return value.has_value() ? value->result_jsonObj : std::nullopt;
}

std::optional<CppMcp::JsonRpcError> TasksEventHelper::taskError(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> value = task(event);
  return value.has_value() ? value->error : std::nullopt;
}

}  // namespace CppMcpClient
