// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace CppMcp {

/**
 * @brief A fixed-size worker pool that runs queued tasks on a bounded set of
 * threads.
 *
 * Replaces the previous thread-per-request/task model (which spawned one
 * `std::thread` per unit of work and reaped handles only at shutdown, growing
 * without bound under load). A small, fixed number of long-lived workers pull
 * `std::function<void()>` tasks off a queue, so thread count is capped
 * regardless of request/task volume. The pending queue is bounded as well, so
 * producers receive `false` instead of growing memory without limit.
 *
 * Thread-safety: `submit()` may be called concurrently from any thread.
 * `join()` is idempotent and blocks until the queue drains and all workers
 * exit; after `join()` further `submit()` calls are ignored.
 *
 * Note: tasks may run concurrently (up to `size()` at once) and in an
 * unspecified order. Callers that need ordering must serialize themselves.
 */
class ThreadPool {
 public:
  /**
   * @brief Constructs and starts a bounded worker pool.
   * @param thread_count Worker count (minimum 1).
   * @param max_pending_tasks Maximum queued tasks. Zero derives a bounded
   * capacity from `thread_count`.
   */
  explicit ThreadPool(std::size_t thread_count,
                      std::size_t max_pending_tasks = 0);

  ~ThreadPool();

  /**
   * @brief Enqueues a task to run on a worker thread.
   *
   * Tasks are `std::function<void()>`; exceptions escaping a task are
   * swallowed so one failing task cannot tear down a worker.
   * @return True when queued, false when empty or after shutdown began.
   */
  bool submit(std::function<void()> task);

  /**
   * @brief Stops accepting new tasks, drains the queue, and joins all workers.
   *
   * Idempotent. Blocks until every already-queued task has finished. Safe to
   * call from the destructor.
   */
  void join();

  /** @brief Number of worker threads. */
  std::size_t size() const;

  /** @brief Reports whether the caller is one of this pool's worker threads. */
  bool ownsCurrentThread() const;

 private:
  void workerLoop();

  std::mutex mu_;
  std::condition_variable cv_;
  std::queue<std::function<void()>> tasks_;
  std::size_t max_pending_tasks_ = 0;
  bool stopping_ = false;
  std::vector<std::thread> workers_;
  std::vector<std::thread::id> worker_ids_;
  std::mutex join_mutex_;
};

}  // namespace CppMcp
