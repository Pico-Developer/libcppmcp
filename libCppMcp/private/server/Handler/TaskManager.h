// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MRTR.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <jsoncons/json.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Thread-safe registry for MCP task state and lifecycle transitions
 * (SEP-2663 tasks extension).
 *
 * Tasks are isolated by `owner` (the authenticated principal in the stateless
 * model; empty for unauthenticated callers). It stores the terminal tool result
 * or JSON-RPC error so `tasks/get` can later return what the underlying request
 * would have returned.
 */
class TaskManager {
 public:
  /**
   * @brief Mutable state for a single MCP task.
   *
   * Callers must hold `mutex` while reading or mutating status/result fields
   * directly.
   */
  struct TaskState {
    mutable std::mutex mutex;

    std::string taskId;
    std::string owner;  // authenticated principal (empty if unauthenticated)
    std::string toolName;
    std::string status = "working";
    std::string statusMessage = "The operation is now in progress.";
    std::string createdAt;
    std::string lastUpdatedAt;
    jsoncons::json ttlMs = nullptr;
    std::chrono::steady_clock::time_point expiresAt{};
    bool hasExpiresAt = false;
    jsoncons::json pollIntervalMs = 5000;
    // Original tool-call arguments, stored so an `input_required` task can
    // be resumed by re-running the tool after `tasks/update`.
    jsoncons::json arguments = nullptr;
    // Outstanding task input requests, populated only while the task is
    // `input_required`; surfaced by tasks/get and task notifications.
    jsoncons::json inputRequests = nullptr;
    std::map<std::string, jsoncons::json> collectedInputResponses;
    std::set<std::string> issuedInputKeys;
    // Internal continuation state retained by the server. Task clients never
    // receive or echo this field; they submit only inputResponses.
    jsoncons::json requestState = nullptr;
    jsoncons::json finalResult = nullptr;
    jsoncons::json finalError = nullptr;
    std::function<bool()> cancelFn;
  };

  std::shared_ptr<TaskState> createToolTask(const std::string &owner,
                                            const std::string &tool_name,
                                            const jsoncons::json &ttl_ms);

  /**
   * @brief Callback invoked after a task's status changes.
   *
   * Used to emit `notifications/tasks` carrying the full DetailedTask. Invoked
   * with no task or registry mutex held -- SEP-2663 (Task Notifications).
   */
  using StatusNotifier =
      std::function<void(const std::shared_ptr<TaskState> &)>;

  /**
   * @brief Sets the status-change notifier. Intended to be set once at setup.
   */
  void setStatusNotifier(StatusNotifier notifier);

  std::shared_ptr<TaskState> getTask(const std::string &task_id,
                                     const std::string &owner = {}) const;

  void setCancelCallback(const std::string &task_id,
                         std::function<bool()> cancelFn);
  bool cancelTask(const std::string &task_id, jsoncons::json &error,
                  const std::string &owner = {});
  void completeTask(const std::string &task_id, const jsoncons::json &result);

  // Moves a task into `input_required`, retaining continuation state
  // server-side and enforcing lifetime-unique input request keys.
  bool setInputRequired(const std::string &task_id,
                        const jsoncons::json &input_requests,
                        const jsoncons::json &request_state);

  struct InputUpdate {
    bool task_was_waiting = false;
    bool invalid_response = false;
    bool state_changed = false;
    bool ready_to_resume = false;
    std::map<std::string, jsoncons::json> input_responses;
    std::optional<std::string> request_state;
  };

  // Accepts known outstanding responses and ignores unknown/already-satisfied
  // keys. Partial updates leave the task input_required; once all outstanding
  // requests are answered, transitions to working and returns the accumulated
  // responses plus internal continuation state.
  InputUpdate submitInputResponses(const std::shared_ptr<TaskState> &task,
                                   const jsoncons::json &input_responses);

  // Mark a task failed due to a JSON-RPC-level error (thrown exception or
  // protocol failure). `tasks/get` will return this error. Tool results with
  // `isError: true` are NOT failures: they complete via completeTask() with the
  // CallToolResult carried in `result`. See SEP-2663 (Task Status).
  void failTask(const std::string &task_id, const jsoncons::json &error);

  // Builds the Task object (taskId/status/timestamps/ttlMs/pollIntervalMs).
  jsoncons::json taskToJson(const std::shared_ptr<TaskState> &task) const;
  // Builds the DetailedTask object: Task plus inline result/error/inputRequests
  // for `tasks/get` (resultType:"complete").
  jsoncons::json detailedTaskToJson(
      const std::shared_ptr<TaskState> &task) const;
  bool isTerminalStatus(const std::string &status) const;

 private:
  static std::string nowIso8601();
  static std::optional<std::string> generateTaskId();
  static void appendTaskFieldsLocked(jsoncons::json &out,
                                     const TaskState &task);
  void purgeExpiredLocked();
  bool reserveOwnerSlotLocked(const std::string &owner);
  void notifyStatus(const std::shared_ptr<TaskState> &task) const;

  mutable std::mutex tasks_mutex_;
  std::map<std::string, std::shared_ptr<TaskState>> tasks_;
  StatusNotifier status_notifier_;
};

}  // namespace CppMcpServer
