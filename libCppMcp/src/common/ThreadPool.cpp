// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/ThreadPool.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace CppMcp {

ThreadPool::ThreadPool(std::size_t thread_count,
                       std::size_t max_pending_tasks) {
  const std::size_t worker_count = std::max<std::size_t>(1, thread_count);
  max_pending_tasks_ = max_pending_tasks == 0
                           ? std::max<std::size_t>(64, worker_count * 64)
                           : max_pending_tasks;
  workers_.reserve(worker_count);
  worker_ids_.reserve(worker_count);
  try {
    for (std::size_t index = 0; index < worker_count; ++index) {
      workers_.emplace_back([this] { workerLoop(); });
      worker_ids_.push_back(workers_.back().get_id());
    }
  } catch (...) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      stopping_ = true;
    }
    cv_.notify_all();
    for (std::thread &worker : workers_) {
      if (worker.joinable()) {
        worker.join();
      }
    }
    throw;
  }
}

ThreadPool::~ThreadPool() { join(); }

bool ThreadPool::submit(std::function<void()> task) {
  if (!task) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (stopping_) {
      return false;
    }
    if (tasks_.size() >= max_pending_tasks_) {
      return false;
    }
    tasks_.push(std::move(task));
  }
  cv_.notify_one();
  return true;
}

void ThreadPool::join() {
  if (ownsCurrentThread()) {
    throw std::logic_error(
        "ThreadPool::join() cannot be called from one of its workers");
  }
  std::lock_guard<std::mutex> join_lock(join_mutex_);
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!stopping_) {
      stopping_ = true;
    }
  }
  cv_.notify_all();
  for (std::thread &worker : workers_) {
    if (worker.joinable()) {
      worker.join();
    }
  }
}

std::size_t ThreadPool::size() const { return workers_.size(); }

bool ThreadPool::ownsCurrentThread() const {
  // Compare against the immutable id snapshot captured at construction rather
  // than live std::thread objects, which join() mutates concurrently.
  const std::thread::id caller = std::this_thread::get_id();
  return std::any_of(worker_ids_.begin(), worker_ids_.end(),
                     [caller](std::thread::id id) { return id == caller; });
}

void ThreadPool::workerLoop() {
  for (;;) {
    std::function<void()> task;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
      if (tasks_.empty()) {
        return;
      }
      task = std::move(tasks_.front());
      tasks_.pop();
    }
    try {
      task();
    } catch (...) {
    }
  }
}

}  // namespace CppMcp
