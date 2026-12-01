// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/Platform/ChildProcess.h"

#include "client/Transport/Transport.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace CppMcpClient {

/**
 * @brief JSON-RPC over stdin/stdout by spawning a child MCP server process.
 *
 * This transport is intended for local stdio-based MCP servers. It starts the
 * server process, then communicates using line-delimited JSON.
 */
class StdioClientTransport final : public Transport {
 public:
  /**
   * @brief Creates a stdio transport that launches a local MCP server process.
   * @param command Executable and arguments used to start the server.
   * @throws std::bad_alloc if state allocation fails.
   */
  explicit StdioClientTransport(std::vector<std::string> command);

  /**
   * @brief Stops the child process and joins reader threads.
   */
  ~StdioClientTransport() override;

  /** @brief Launches the child process and starts stdout/stderr reader threads.
   * @throws std::runtime_error on launch failure. */
  bool start() override;
  /** @brief Stops reader threads and terminates the child process if still
   * running. */
  void stop() override;
  /** @brief Writes one newline-delimited JSON-RPC message to child stdin.
   * @param message_jsonObj Complete serialized JSON-RPC message. */
  SendResult sendMessage(std::string_view message_jsonObj) override;

 private:
  void processStdoutLine(const std::string &line);
  void readLoop();
  void drainStderrLoop();

  std::vector<std::string> command_;

  std::atomic<bool> stopping_{false};
  std::thread reader_;
  std::thread stderr_reader_;

  std::unique_ptr<CppMcp::ChildProcess> process_;
  std::mutex lifecycle_mutex_;
  std::mutex write_mu_;
};

}  // namespace CppMcpClient
