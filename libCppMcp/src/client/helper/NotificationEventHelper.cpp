// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/helper/NotificationEventHelper.h"

#include "private/client/helper/EventExtraction.h"
#include "private/common/MCPTypesJson.h"

#include "client/helper/TasksEventHelper.h"
#include "common/MCPDefines.h"

namespace CppMcpClient {

bool NotificationEventHelper::isNotification(const ClientEvent &event) {
  switch (event.type) {
    case ClientEventType::ToolsListChanged:
    case ClientEventType::PromptsListChanged:
    case ClientEventType::ResourcesListChanged:
    case ClientEventType::ResourceUpdated:
    case ClientEventType::Progress:
    case ClientEventType::LogMessage:
    case ClientEventType::TaskUpdated:
    case ClientEventType::GenericNotification:
    case ClientEventType::SubscriptionStarted:
      return true;
    case ClientEventType::Started:
    case ClientEventType::Stopped:
    case ClientEventType::TransportError:
    case ClientEventType::RequestCompleted:
    case ClientEventType::RequestFailed:
    case ClientEventType::RequestTimedOut:
    case ClientEventType::RequestCancelled:
    case ClientEventType::Discovery:
    case ClientEventType::SamplingRequest:
    case ClientEventType::ElicitationRequest:
    case ClientEventType::RootsRequest:
    case ClientEventType::CustomRequest:
      return false;
  }
  return false;
}

std::optional<std::string> NotificationEventHelper::paramsJsonObj(
    const ClientEvent &event) {
  if (!isNotification(event)) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> parsed =
      EventExtraction::eventData(event);
  return parsed.has_value() && parsed->is_object()
             ? std::optional<std::string>(CppMcp::jsonObjFromJson(*parsed))
             : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::subscriptionId(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  if (!isNotification(event) || !value.has_value() || !value->is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *meta =
      EventExtraction::objectMember(*value, CppMcp::kKeyMeta);
  if (meta == nullptr) {
    return std::nullopt;
  }
  const jsoncons::json *id =
      CppMcp::findMember(*meta, CppMcp::kMetaSubscriptionId);
  if (id == nullptr) {
    return std::nullopt;
  }
  if (id->is_string()) {
    return id->as<std::string>();
  }
  if (id->is_int64()) {
    return std::to_string(id->as<std::int64_t>());
  }
  if (id->is_uint64()) {
    return std::to_string(id->as<std::uint64_t>());
  }
  return std::nullopt;
}

std::optional<CppMcp::SubscriptionFilter>
NotificationEventHelper::acceptedFilter(const ClientEvent &event) {
  if (event.type != ClientEventType::SubscriptionStarted) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  const jsoncons::json *filter =
      value.has_value() && value->is_object()
          ? EventExtraction::objectMember(*value, "notifications")
          : nullptr;
  return filter == nullptr ? std::nullopt
                           : CppMcp::subscriptionFilterFromJson(*filter);
}

std::optional<CppMcp::ProgressToken> NotificationEventHelper::progressToken(
    const ClientEvent &event) {
  const std::optional<CppMcp::ProgressNotification> parsed =
      progressResult(event);
  return parsed.has_value()
             ? std::optional<CppMcp::ProgressToken>(parsed->token)
             : std::nullopt;
}

std::optional<CppMcp::ProgressNotification>
NotificationEventHelper::progressResult(const ClientEvent &event) {
  if (event.type != ClientEventType::Progress) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  return value.has_value() ? CppMcp::progressNotificationFromJson(*value)
                           : std::nullopt;
}

std::optional<double> NotificationEventHelper::progress(
    const ClientEvent &event) {
  const std::optional<CppMcp::ProgressNotification> parsed =
      progressResult(event);
  return parsed.has_value() ? std::optional<double>(parsed->progress)
                            : std::nullopt;
}

std::optional<double> NotificationEventHelper::total(const ClientEvent &event) {
  const std::optional<CppMcp::ProgressNotification> parsed =
      progressResult(event);
  return parsed.has_value() ? parsed->total : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::progressMessage(
    const ClientEvent &event) {
  const std::optional<CppMcp::ProgressNotification> parsed =
      progressResult(event);
  return parsed.has_value() ? parsed->message : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::logLevel(
    const ClientEvent &event) {
  const std::optional<CppMcp::LogMessageNotification> parsed = logResult(event);
  return parsed.has_value()
             ? std::optional<std::string>(CppMcp::toString(parsed->level))
             : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::logger(
    const ClientEvent &event) {
  const std::optional<CppMcp::LogMessageNotification> parsed = logResult(event);
  return parsed.has_value() ? parsed->logger : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::logDataJsonVal(
    const ClientEvent &event) {
  const std::optional<CppMcp::LogMessageNotification> parsed = logResult(event);
  return parsed.has_value() ? std::optional<std::string>(parsed->data_jsonval)
                            : std::nullopt;
}

std::optional<CppMcp::LogMessageNotification>
NotificationEventHelper::logResult(const ClientEvent &event) {
  if (event.type != ClientEventType::LogMessage) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  return value.has_value() ? CppMcp::logMessageNotificationFromJson(*value)
                           : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::resourceUri(
    const ClientEvent &event) {
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  return event.type == ClientEventType::ResourceUpdated && value.has_value()
             ? EventExtraction::stringMember(*value, "uri")
             : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::taskId(
    const ClientEvent &event) {
  const std::optional<CppMcp::Task> parsed = task(event);
  return parsed.has_value() ? std::optional<std::string>(parsed->taskId)
                            : std::nullopt;
}

std::optional<std::string> NotificationEventHelper::taskStatus(
    const ClientEvent &event) {
  return TasksEventHelper::status(event);
}

std::optional<CppMcp::Task> NotificationEventHelper::task(
    const ClientEvent &event) {
  if (event.type != ClientEventType::TaskUpdated) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> value = EventExtraction::eventData(event);
  return value.has_value() ? CppMcp::taskFromJson(*value) : std::nullopt;
}

}  // namespace CppMcpClient
