// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"
#include "common/MRTR.h"

#include <optional>
#include <string>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for notification and subscription events.
 */
namespace NotificationEventHelper {
/**
 * @brief Reports whether an event is any server notification event.
 * @param event Event to inspect.
 * @return True for progress, logging, list changes, resource/task updates,
 * generic notifications, or subscription acknowledgement.
 */
bool isNotification(const ClientEvent &event);

/**
 * @brief Returns the serialized notification params object.
 * @param event Notification event.
 * @return Owned params object, or nullopt.
 */
std::optional<std::string> paramsJsonObj(const ClientEvent &event);

/**
 * @brief Extracts a notification subscription id.
 * @param event Notification event.
 * @return String or integer id converted to text, or nullopt.
 */
std::optional<std::string> subscriptionId(const ClientEvent &event);

/**
 * @brief Returns the accepted subscription notification filter.
 * @param event `SubscriptionStarted` event.
 * @return Owned typed filter, or nullopt.
 */
std::optional<CppMcp::SubscriptionFilter> acceptedFilter(
    const ClientEvent &event);

/**
 * @brief Returns a progress token.
 * @param event `Progress` event.
 * @return Owned typed token, or nullopt.
 */
std::optional<CppMcp::ProgressToken> progressToken(const ClientEvent &event);

/**
 * @brief Parses a complete progress notification.
 * @param event `Progress` event.
 * @return Owned progress value, or nullopt.
 */
std::optional<CppMcp::ProgressNotification> progressResult(
    const ClientEvent &event);

/**
 * @brief Extracts the current progress value.
 * @param event `Progress` event.
 * @return Progress number, or nullopt.
 */
std::optional<double> progress(const ClientEvent &event);

/**
 * @brief Extracts the optional progress total.
 * @param event `Progress` event.
 * @return Total number, or nullopt.
 */
std::optional<double> total(const ClientEvent &event);

/**
 * @brief Extracts the optional progress message.
 * @param event `Progress` event.
 * @return Message, or nullopt.
 */
std::optional<std::string> progressMessage(const ClientEvent &event);

/**
 * @brief Extracts a log severity.
 * @param event `LogMessage` event.
 * @return Logging level, or nullopt.
 */
std::optional<std::string> logLevel(const ClientEvent &event);

/**
 * @brief Extracts an optional logger name.
 * @param event `LogMessage` event.
 * @return Logger name, or nullopt.
 */
std::optional<std::string> logger(const ClientEvent &event);

/**
 * @brief Returns arbitrary log data.
 * @param event `LogMessage` event.
 * @return Owned serialized value, or nullopt.
 */
std::optional<std::string> logDataJsonVal(const ClientEvent &event);

/**
 * @brief Parses a complete log notification.
 * @param event `LogMessage` event.
 * @return Owned log value, or nullopt.
 */
std::optional<CppMcp::LogMessageNotification> logResult(
    const ClientEvent &event);

/**
 * @brief Extracts an updated Resource URI.
 * @param event `ResourceUpdated` event.
 * @return URI, or nullopt.
 */
std::optional<std::string> resourceUri(const ClientEvent &event);

/**
 * @brief Extracts a task id from a task update notification.
 * @param event `TaskUpdated` event.
 * @return Task id, or nullopt.
 */
std::optional<std::string> taskId(const ClientEvent &event);

/**
 * @brief Extracts a task status from a task update notification.
 * @param event `TaskUpdated` event.
 * @return Status, or nullopt.
 */
std::optional<std::string> taskStatus(const ClientEvent &event);

/**
 * @brief Parses a complete Task update.
 * @param event `TaskUpdated` event.
 * @return Owned Task value, or nullopt.
 */
std::optional<CppMcp::Task> task(const ClientEvent &event);
}  // namespace NotificationEventHelper

}  // namespace CppMcpClient
