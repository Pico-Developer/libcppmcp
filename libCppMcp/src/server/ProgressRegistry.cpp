// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/ProgressRegistry.h"

#include <cmath>

namespace CppMcpServer {

void ProgressRegistry::activate(const std::string &stream_key,
                                const jsoncons::json &progressToken) {
  if (stream_key.empty() || !CppMcp::isProgressToken(progressToken)) {
    return;
  }
  const auto key =
      std::make_pair(stream_key, CppMcp::jsonRpcIdToKey(progressToken));
  std::lock_guard<std::mutex> lock(mutex_);
  last_value_[key] = std::nullopt;
}

bool ProgressRegistry::record(const std::string &stream_key,
                              const jsoncons::json &progressToken,
                              double progress) {
  if (stream_key.empty() || !CppMcp::isProgressToken(progressToken) ||
      !std::isfinite(progress)) {
    return false;
  }
  const auto key =
      std::make_pair(stream_key, CppMcp::jsonRpcIdToKey(progressToken));
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = last_value_.find(key);
  if (it == last_value_.end()) {
    return false;
  }
  if (it->second.has_value() && progress <= *it->second) {
    return false;
  }
  last_value_[key] = progress;
  return true;
}

void ProgressRegistry::clear(const std::string &stream_key,
                             const jsoncons::json &progressToken) {
  if (stream_key.empty() || !CppMcp::isProgressToken(progressToken)) {
    return;
  }
  const auto key =
      std::make_pair(stream_key, CppMcp::jsonRpcIdToKey(progressToken));
  std::lock_guard<std::mutex> lock(mutex_);
  last_value_.erase(key);
}

}  // namespace CppMcpServer
