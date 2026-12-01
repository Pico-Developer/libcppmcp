// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Logger.h"

#include "private/common/Platform/Time.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>

namespace CppMcpServer {

namespace {
std::mutex &loggerMutex() {
  static std::mutex mu;
  return mu;
}
}  // namespace

// Logger
// ============================================================================

// Logger::getCurrentTimestamp
// ---------------------------------------------------------------------------
std::string Logger::getCurrentTimestamp() {
  auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      now.time_since_epoch()) %
                  1000;

  std::tm tm{};
  if (!CppMcp::toLocalTime(tt, tm)) {
    return std::string();
  }

  std::stringstream ss;
  ss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
  ss << '.' << std::setfill('0') << std::setw(3) << ms.count();

  return ss.str();
}

// Logger::logEvent
// ---------------------------------------------------------------------------
void Logger::logEvent(const std::string &message) {
  // Log to stderr to avoid mixing with stdout payload used by JSON-RPC stdio
  // transport
  std::lock_guard<std::mutex> lock(loggerMutex());
  std::cerr << "[" << getCurrentTimestamp() << "] " << message << '\n';
}

}  // namespace CppMcpServer
