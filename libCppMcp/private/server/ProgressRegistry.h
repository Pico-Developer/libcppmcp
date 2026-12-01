// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace CppMcpServer {

/**
 * @brief Tracks the last progress value emitted per (stream, progressToken) so
 * the server can enforce the MCP monotonic-progress rule.
 *
 * MCP requires `notifications/progress` values to strictly increase and to stop
 * after completion (basic/patterns/progress.md). This registry records the
 * last accepted value keyed by response-stream key + progress token; stale or
 * regressing values are rejected. State lives only for the duration of an
 * ordinary in-flight request and is cleared when that request completes. Task
 * execution does not support progress notifications.
 *
 * Thread-safety: all methods are safe to call concurrently.
 */
class ProgressRegistry {
 public:
  /**
   * @brief Marks a request/token pair active before handler dispatch.
   */
  void activate(const std::string &stream_key,
                const jsoncons::json &progressToken);

  /**
   * @brief Records a progress value, enforcing strict monotonicity.
   * @param stream_key Response-stream key (request id) carrying the progress.
   * @param progressToken Progress token supplied in the request `_meta`.
   * @param progress Candidate progress value.
   * @return True when the value is valid and strictly greater than the last
   * recorded value for this (stream, token); false when the inputs are invalid
   * or the value does not advance.
   */
  bool record(const std::string &stream_key,
              const jsoncons::json &progressToken, double progress);

  /**
   * @brief Clears the recorded progress state for a (stream, token) pair.
   *
   * Called when a request completes so a later request reusing the same token
   * starts fresh. No-op for invalid inputs or unknown keys.
   */
  void clear(const std::string &stream_key,
             const jsoncons::json &progressToken);

 private:
  std::mutex mutex_;
  std::map<std::pair<std::string, std::string>, std::optional<double>>
      last_value_;
};

}  // namespace CppMcpServer
