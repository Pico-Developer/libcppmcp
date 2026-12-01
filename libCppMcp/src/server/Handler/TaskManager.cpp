// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/TaskManager.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/Platform/SecureRandom.h"
#include "private/common/Platform/Time.h"

#include "common/MCPDefines.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace CppMcpServer {

namespace {
constexpr size_t kTaskRandomBytes = 16;
constexpr size_t kMaxTasksPerOwner = 256;
constexpr int64_t kDefaultTaskTtlMs = 60LL * 60LL * 1000LL;
constexpr int64_t kMaxTaskTtlMs = 24LL * 60LL * 60LL * 1000LL;

int64_t taskTtlMsOrDefault(const jsoncons::json &ttl) {
  // Receivers MAY override the requested ttl; clamp the client-supplied value
  // to a sane default and a hard maximum to bound how long task state is
  // stored. See SEP-2663 (TTL and Resource Management).
  int64_t value = kDefaultTaskTtlMs;
  if (ttl.is_int64()) {
    value = ttl.as<int64_t>();
  } else if (ttl.is_uint64()) {
    value = static_cast<int64_t>(std::min<uint64_t>(
        ttl.as<uint64_t>(), static_cast<uint64_t>(kMaxTaskTtlMs)));
  } else if (ttl.is_double()) {
    const double candidate = ttl.as<double>();
    if (std::isfinite(candidate) && candidate > 0.0) {
      value = candidate >= static_cast<double>(kMaxTaskTtlMs)
                  ? kMaxTaskTtlMs
                  : static_cast<int64_t>(candidate);
    }
  }
  if (value <= 0) {
    value = kDefaultTaskTtlMs;
  }
  if (value > kMaxTaskTtlMs) {
    value = kMaxTaskTtlMs;
  }
  return value;
}
}  // namespace

std::string TaskManager::nowIso8601() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  if (!CppMcp::toUtcTime(tt, tm)) {
    return std::string();
  }
  std::ostringstream oss;
  oss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
  return oss.str();
}

std::optional<std::string> TaskManager::generateTaskId() {
  // Task IDs must be unguessable: anyone who guesses a task ID could read its
  // result, so IDs are built from cryptographically secure random bytes. See
  // SEP-2663 (Security Considerations: Task Isolation and Access Control).
  std::array<unsigned char, kTaskRandomBytes> bytes{};
  if (!CppMcp::fillSecureRandom(bytes.data(), bytes.size())) {
    return std::nullopt;
  }
  std::ostringstream oss;
  oss << "task_" << std::hex << std::setfill('0');
  for (unsigned char b : bytes) {
    oss << std::setw(2) << static_cast<unsigned int>(b);
  }
  return oss.str();
}

void TaskManager::purgeExpiredLocked() {
  const auto now = std::chrono::steady_clock::now();
  for (auto it = tasks_.begin(); it != tasks_.end();) {
    auto task = it->second;
    assert(task != nullptr);
    std::lock_guard<std::mutex> lock(task->mutex);
    const bool expired = task->hasExpiresAt && task->expiresAt <= now;
    if (expired) {
      it = tasks_.erase(it);
    } else {
      ++it;
    }
  }
}

bool TaskManager::reserveOwnerSlotLocked(const std::string &owner) {
  // Cap concurrent tasks per owner to resist resource-exhaustion attacks,
  // evicting retained terminal tasks first. Never evict active work: if all
  // slots are active, reject creation instead. See SEP-2663 (Security
  // Considerations: Resource Management).
  size_t count = 0;
  for (const auto &kv : tasks_) {
    assert(kv.second != nullptr);
    if (kv.second->owner == owner) {
      ++count;
    }
  }
  while (count >= kMaxTasksPerOwner) {
    auto victim = tasks_.end();
    for (auto it = tasks_.begin(); it != tasks_.end(); ++it) {
      assert(it->second != nullptr);
      if (it->second->owner != owner) {
        continue;
      }
      std::lock_guard<std::mutex> lock(it->second->mutex);
      if (isTerminalStatus(it->second->status)) {
        victim = it;
        break;
      }
    }
    if (victim == tasks_.end()) {
      return false;
    }
    tasks_.erase(victim);
    --count;
  }
  return true;
}

std::shared_ptr<TaskManager::TaskState> TaskManager::createToolTask(
    const std::string &owner, const std::string &tool_name,
    const jsoncons::json &ttl_ms) {
  auto task = std::make_shared<TaskState>();
  const std::optional<std::string> generated_id = generateTaskId();
  if (!generated_id.has_value()) {
    return nullptr;
  }
  task->taskId = *generated_id;
  task->owner = owner;
  task->toolName = tool_name;
  task->createdAt = nowIso8601();
  task->lastUpdatedAt = task->createdAt;
  const int64_t ttl = taskTtlMsOrDefault(ttl_ms);
  task->ttlMs = ttl;
  task->expiresAt =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(ttl);
  task->hasExpiresAt = true;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    purgeExpiredLocked();
    if (!reserveOwnerSlotLocked(owner)) {
      return nullptr;
    }
    while (tasks_.find(task->taskId) != tasks_.end()) {
      const std::optional<std::string> replacement = generateTaskId();
      if (!replacement.has_value()) {
        return nullptr;
      }
      task->taskId = *replacement;
    }
    tasks_[task->taskId] = task;
  }
  return task;
}

void TaskManager::setStatusNotifier(StatusNotifier notifier) {
  std::lock_guard<std::mutex> lock(tasks_mutex_);
  status_notifier_ = std::move(notifier);
}

void TaskManager::notifyStatus(const std::shared_ptr<TaskState> &task) const {
  assert(task != nullptr);
  StatusNotifier notifier;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    notifier = status_notifier_;
  }
  if (notifier) {
    notifier(task);
  }
}

std::shared_ptr<TaskManager::TaskState> TaskManager::getTask(
    const std::string &task_id, const std::string &owner) const {
  std::lock_guard<std::mutex> lock(tasks_mutex_);
  const_cast<TaskManager *>(this)->purgeExpiredLocked();
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return nullptr;
  }
  // Tasks are bound to their owner (authenticated principal, or the empty
  // unauthenticated owner). The owner must match exactly so an anonymous caller
  // cannot read or mutate an authenticated caller's task by guessing its id.
  // See SEP-2663 (Task Isolation and Access Control).
  if (it->second->owner != owner) {
    return nullptr;
  }
  return it->second;
}

void TaskManager::setCancelCallback(const std::string &task_id,
                                    std::function<bool()> cancelFn) {
  std::shared_ptr<TaskState> task;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    purgeExpiredLocked();
    auto it = tasks_.find(task_id);
    if (it == tasks_.end()) {
      return;
    }
    task = it->second;
  }
  std::lock_guard<std::mutex> lock(task->mutex);
  task->cancelFn = std::move(cancelFn);
}

bool TaskManager::cancelTask(const std::string &task_id, jsoncons::json &error,
                             const std::string &owner) {
  auto task = getTask(task_id, owner);
  if (!task) {
    error[CppMcp::kKeyCode] =
        CppMcp::toInt(CppMcp::JsonRpcErrorCode::InvalidParams);
    error[CppMcp::kKeyMessage] = "Task not found: " + task_id;
    return false;
  }

  std::function<bool()> cancelFn;
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (isTerminalStatus(task->status)) {
      // SEP-2663 (Task Cancellation): the server MUST acknowledge cancel with
      // an empty result; an error is only appropriate for an UNKNOWN taskId. A
      // known task that already reached a terminal status is acknowledged
      // (idempotent no-op) rather than rejected.
      return true;
    }
    cancelFn = task->cancelFn;
    task->status = "cancelled";
    task->statusMessage = "The task was cancelled by request.";
    // A CancelledTask carries only status (+ optional statusMessage); it MUST
    // NOT carry an `error` field. See SEP-2663 (Data Types: CancelledTask).
    task->finalError = jsoncons::json::null();
    task->lastUpdatedAt = nowIso8601();
  }
  if (cancelFn) {
    (void)cancelFn();
  }
  notifyStatus(task);
  return true;
}

bool TaskManager::setInputRequired(const std::string &task_id,
                                   const jsoncons::json &input_requests,
                                   const jsoncons::json &request_state) {
  std::shared_ptr<TaskState> task;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    purgeExpiredLocked();
    auto it = tasks_.find(task_id);
    if (it == tasks_.end()) {
      return false;
    }
    task = it->second;
  }
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (isTerminalStatus(task->status) || !input_requests.is_object() ||
        input_requests.empty()) {
      return false;
    }
    std::vector<std::string> keys;
    for (const auto &member : input_requests.object_range()) {
      const std::string &key = member.key();
      if (key.empty() || !member.value().is_object() ||
          task->issuedInputKeys.find(key) != task->issuedInputKeys.end()) {
        return false;
      }
      const jsoncons::json *method =
          CppMcp::findMember(member.value(), CppMcp::kKeyMethod);
      const jsoncons::json *params =
          CppMcp::findMember(member.value(), CppMcp::kKeyParams);
      if (method == nullptr || !method->is_string() ||
          method->as<std::string>().empty() ||
          (params != nullptr && !params->is_object())) {
        return false;
      }
      keys.push_back(key);
    }
    for (const std::string &key : keys) {
      task->issuedInputKeys.insert(key);
    }
    task->inputRequests = input_requests;
    task->requestState = request_state;
    task->collectedInputResponses.clear();
    task->status = "input_required";
    task->statusMessage = "The task is waiting for additional input.";
    task->lastUpdatedAt = nowIso8601();
  }
  notifyStatus(task);
  return true;
}

TaskManager::InputUpdate TaskManager::submitInputResponses(
    const std::shared_ptr<TaskState> &task,
    const jsoncons::json &input_responses) {
  InputUpdate update;
  if (!task || !input_responses.is_object()) {
    return update;
  }
  for (const auto &member : input_responses.object_range()) {
    if (member.key().empty() || !member.value().is_object()) {
      return update;
    }
  }
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (task->status != "input_required" || !task->inputRequests.is_object()) {
      return update;
    }
    update.task_was_waiting = true;

    // Validate every currently outstanding response before changing task
    // state. Unknown/already-satisfied keys remain ignored per SEP-2663, but a
    // recognized key must contain a valid response for the original request
    // method (MRTR recommends parsing/validation before application code sees
    // client input).
    for (const auto &member : input_responses.object_range()) {
      const auto request_it = task->inputRequests.find(member.key());
      if (request_it == task->inputRequests.object_range().end()) {
        continue;
      }
      const jsoncons::json &request = request_it->value();
      const jsoncons::json *method =
          CppMcp::findMember(request, CppMcp::kKeyMethod);
      if (method == nullptr || !method->is_string()) {
        update.invalid_response = true;
        return update;
      }
      const std::string method_name = method->as<std::string>();
      const bool canonical_method =
          method_name ==
              CppMcp::toString(CppMcp::MethodNames::SamplingCreateMessage) ||
          method_name ==
              CppMcp::toString(CppMcp::MethodNames::ElicitationCreate) ||
          method_name == CppMcp::toString(CppMcp::MethodNames::RootsList);
      if (canonical_method) {
        const std::optional<CppMcp::InputRequest> input_request =
            CppMcp::inputRequestFromJson(request, false);
        if (!input_request.has_value() ||
            !CppMcp::inputResponseFromJson(*input_request, member.value())
                 .has_value()) {
          update.invalid_response = true;
          return update;
        }
      }
    }

    for (const auto &member : input_responses.object_range()) {
      const std::string &key = member.key();
      if (task->inputRequests.contains(key) &&
          task->collectedInputResponses.find(key) ==
              task->collectedInputResponses.end()) {
        task->collectedInputResponses[key] = member.value();
        task->inputRequests.erase(key);
        update.state_changed = true;
      }
    }
    if (!task->inputRequests.empty()) {
      task->lastUpdatedAt = nowIso8601();
      return update;
    }

    update.ready_to_resume = true;
    update.input_responses = task->collectedInputResponses;
    if (task->requestState.is_string()) {
      update.request_state = task->requestState.as<std::string>();
    }
    task->collectedInputResponses.clear();
    task->inputRequests = nullptr;
    task->requestState = nullptr;
    task->status = "working";
    task->statusMessage = "Input received, resuming operation.";
    task->lastUpdatedAt = nowIso8601();
  }
  if (update.ready_to_resume) {
    notifyStatus(task);
  } else if (update.state_changed) {
    notifyStatus(task);
  }
  return update;
}

void TaskManager::completeTask(const std::string &task_id,
                               const jsoncons::json &result) {
  std::shared_ptr<TaskState> task;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    purgeExpiredLocked();
    auto it = tasks_.find(task_id);
    if (it == tasks_.end()) {
      return;
    }
    task = it->second;
  }
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (isTerminalStatus(task->status)) {
      return;
    }
    task->finalResult = result;
    task->status = "completed";
    task->statusMessage = "The task completed successfully.";
    task->lastUpdatedAt = nowIso8601();
  }
  notifyStatus(task);
}

void TaskManager::failTask(const std::string &task_id,
                           const jsoncons::json &error) {
  std::shared_ptr<TaskState> task;
  {
    std::lock_guard<std::mutex> lock(tasks_mutex_);
    purgeExpiredLocked();
    auto it = tasks_.find(task_id);
    if (it == tasks_.end()) {
      return;
    }
    task = it->second;
  }
  {
    std::lock_guard<std::mutex> lock(task->mutex);
    if (isTerminalStatus(task->status)) {
      return;
    }
    task->finalError = error;
    task->status = "failed";
    task->statusMessage = error.get_value_or<std::string>(
        CppMcp::kKeyMessage, std::string("The task failed."));
    task->lastUpdatedAt = nowIso8601();
  }
  notifyStatus(task);
}

jsoncons::json TaskManager::taskToJson(
    const std::shared_ptr<TaskState> &task) const {
  jsoncons::json out(jsoncons::json_object_arg);
  if (!task) {
    return out;
  }
  std::lock_guard<std::mutex> lock(task->mutex);
  appendTaskFieldsLocked(out, *task);
  return out;
}

void TaskManager::appendTaskFieldsLocked(jsoncons::json &out,
                                         const TaskState &task) {
  // Task responses MUST carry createdAt and lastUpdatedAt (ISO 8601) and the
  // actual ttlMs; pollIntervalMs is an optional polling hint. See SEP-2663
  // (Data Types: Task).
  out["taskId"] = task.taskId;
  out["status"] = task.status;
  if (!task.statusMessage.empty()) {
    out["statusMessage"] = task.statusMessage;
  }
  out["createdAt"] = task.createdAt;
  out["lastUpdatedAt"] = task.lastUpdatedAt;
  out["ttlMs"] = task.ttlMs;
  if (task.pollIntervalMs.is_int64() || task.pollIntervalMs.is_uint64()) {
    out["pollIntervalMs"] = task.pollIntervalMs;
  }
}

jsoncons::json TaskManager::detailedTaskToJson(
    const std::shared_ptr<TaskState> &task) const {
  if (!task) {
    return jsoncons::json(jsoncons::json_object_arg);
  }
  jsoncons::json out(jsoncons::json_object_arg);
  // DetailedTask augments Task with the inline outcome so `tasks/get` returns
  // the completed result, the failure error, or the pending input requests.
  std::lock_guard<std::mutex> lock(task->mutex);
  appendTaskFieldsLocked(out, *task);
  out[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  if (task->status == "input_required") {
    if (task->inputRequests.is_object()) {
      out[CppMcp::kKeyInputRequests] = task->inputRequests;
    }
  } else if (task->status == "completed" ||
             (task->status == "failed" && !task->finalResult.is_null())) {
    if (task->finalResult.is_object()) {
      out[CppMcp::kKeyResult] = task->finalResult;
    }
  } else if (task->status == "failed" && task->finalError.is_object()) {
    // Only `failed` carries an error; a `cancelled` task exposes status only
    // (no error/result) per SEP-2663 (Data Types: CancelledTask).
    out[CppMcp::kKeyError] = task->finalError;
  }
  return out;
}

bool TaskManager::isTerminalStatus(const std::string &status) const {
  return status == "completed" || status == "failed" || status == "cancelled";
}

}  // namespace CppMcpServer
