// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "client/ClientEvent.h"
#include "common/MRTR.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace CppMcpClient {

/**
 * @brief Convenience accessors for task creation, polling, and Task objects.
 */
namespace TasksEventHelper {
/**
 * @brief Reports whether a completed request created a Task.
 * @param event Successful request event.
 * @return True when `resultType` is `task` and `taskId` is a string.
 */
bool isTaskCreated(const ClientEvent &event);

/**
 * @brief Returns the Task object carried by a task-related event.
 * @param event Task creation, `tasks/get`, or `TaskUpdated` event.
 * @return Owned typed Task, or nullopt when malformed.
 */
std::optional<CppMcp::Task> task(const ClientEvent &event);

/**
 * @brief Extracts a Task id.
 * @param event Task-related event.
 * @return Task id, or nullopt.
 */
std::optional<std::string> taskId(const ClientEvent &event);

/**
 * @brief Extracts a Task status.
 * @param event Task-related event.
 * @return Status, or nullopt.
 */
std::optional<std::string> status(const ClientEvent &event);

/**
 * @brief Extracts the optional Task status message.
 * @param event Task-related event.
 * @return Status message, or nullopt.
 */
std::optional<std::string> statusMessage(const ClientEvent &event);

/**
 * @brief Extracts an optional Task poll interval in milliseconds.
 * @param event Task-related event.
 * @return Poll interval, or nullopt.
 */
std::optional<std::int64_t> pollIntervalMs(const ClientEvent &event);

/**
 * @brief Returns a Task's outstanding input requests.
 * @param event Task-related event.
 * @return Owned key-to-request map, or empty when absent or malformed.
 */
std::map<std::string, CppMcp::InputRequest> inputRequests(
    const ClientEvent &event);

/**
 * @brief Returns a completed Task's method result.
 * @param event Task-related event.
 * @return Owned serialized result object, or nullopt.
 */
std::optional<std::string> taskResultJsonObj(const ClientEvent &event);

/**
 * @brief Returns a failed Task's error object.
 * @param event Task-related event.
 * @return Owned typed error, or nullopt.
 */
std::optional<CppMcp::JsonRpcError> taskError(const ClientEvent &event);
}  // namespace TasksEventHelper

}  // namespace CppMcpClient
