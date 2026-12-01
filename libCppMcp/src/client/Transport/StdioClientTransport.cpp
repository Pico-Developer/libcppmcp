// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/Transport/StdioClientTransport.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/Platform/ChildProcess.h"

#include <optional>
#include <utility>

namespace CppMcpClient {

StdioClientTransport::StdioClientTransport(std::vector<std::string> command)
    : command_(std::move(command)), process_(CppMcp::createChildProcess()) {}

StdioClientTransport::~StdioClientTransport() { stop(); }

bool StdioClientTransport::start() {
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  if (command_.empty() || process_ == nullptr) {
    return false;
  }
  if (reader_.joinable() || stderr_reader_.joinable()) {
    return true;
  }
  stopping_.store(false);
  if (!process_->start(command_)) {
    stopping_.store(true);
    return false;
  }

  // basic/transports.md (stdio): the client reads JSON-RPC messages from the
  // server's stdout and drains stderr separately (which may carry logs, not
  // just errors).
  reader_ = std::thread(&StdioClientTransport::readLoop, this);
  stderr_reader_ = std::thread(&StdioClientTransport::drainStderrLoop, this);
  return true;
}

void StdioClientTransport::stop() {
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  stopping_.store(true);
  {
    std::lock_guard<std::mutex> write_lock(write_mu_);
    if (process_ != nullptr) {
      process_->stop();
    }
  }

  if (reader_.joinable()) {
    reader_.join();
  }
  if (stderr_reader_.joinable()) {
    stderr_reader_.join();
  }
}

Transport::SendResult StdioClientTransport::sendMessage(
    std::string_view message_jsonObj) {
  if (stopping_.load()) {
    return SendResult::Failed;
  }
  std::string payload(message_jsonObj);
  payload.push_back('\n');
  // basic/transports.md (stdio): messages are newline-delimited and MUST NOT
  // contain embedded newlines. A compact JSON payload preserves that rule.
  std::lock_guard<std::mutex> lock(write_mu_);
  if (stopping_.load() || process_ == nullptr ||
      !process_->writeStdin(payload.data(), payload.size())) {
    return SendResult::Failed;
  }
  return SendResult::Accepted;
}

void StdioClientTransport::processStdoutLine(const std::string &line) {
  if (line.empty() || line.size() > CppMcp::kMcpMaxMessageBytes) {
    return;
  }
  const std::optional<jsoncons::json> parsed = CppMcp::parseJson(line);
  if (parsed.has_value() && parsed->is_object()) {
    dispatchMessage(line);
  }
}

void StdioClientTransport::readLoop() {
  if (process_ == nullptr) {
    return;
  }

  std::string pending;
  bool discarding_oversized_line = false;
  char buffer[8192];
  while (!stopping_.load()) {
    const std::ptrdiff_t read_count =
        process_->readStdout(buffer, sizeof(buffer));
    if (read_count <= 0) {
      break;
    }
    const std::size_t count = static_cast<std::size_t>(read_count);
    pending.append(buffer, count);
    std::string::size_type newline;
    while ((newline = pending.find('\n')) != std::string::npos) {
      std::string line = pending.substr(0, newline);
      pending.erase(0, newline + 1);
      if (discarding_oversized_line) {
        discarding_oversized_line = false;
        continue;
      }
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      processStdoutLine(line);
    }
    if (pending.size() > CppMcp::kMcpMaxMessageBytes) {
      pending.clear();
      discarding_oversized_line = true;
    }
  }
  if (!discarding_oversized_line && !pending.empty() &&
      pending.size() <= CppMcp::kMcpMaxMessageBytes) {
    if (pending.back() == '\r') {
      pending.pop_back();
    }
    processStdoutLine(pending);
  }
}

void StdioClientTransport::drainStderrLoop() {
  if (process_ == nullptr) {
    return;
  }
  // basic/transports.md (stdio): the server MAY log to stderr and the client
  // SHOULD NOT treat stderr output as an error. We continuously drain it to
  // keep the pipe from filling up (which would block the child) without
  // interpreting its contents.
  char buffer[1024];
  while (!stopping_.load()) {
    if (process_->readStderr(buffer, sizeof(buffer)) <= 0) {
      break;
    }
  }
}

}  // namespace CppMcpClient
