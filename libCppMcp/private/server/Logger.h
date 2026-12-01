// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

namespace CppMcpServer {

/**
 * @brief Centralized logging utility for the MCP Server.
 *
 * Writes diagnostic events to standard error so stdio protocol output remains
 * reserved for JSON-RPC messages. Protocol request parameters, response
 * bodies, credentials, and application exception text must not be logged.
 */
class Logger {
 public:
  /**
   * @brief Logs a general system event.
   * @param message Non-sensitive diagnostic message.
   */
  static void logEvent(const std::string &message);

 private:
  static std::string getCurrentTimestamp();
};

}  // namespace CppMcpServer
