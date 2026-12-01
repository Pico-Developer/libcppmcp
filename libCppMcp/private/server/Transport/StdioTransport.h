// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/Platform/StdinReader.h"

#include "server/Transport/Transport.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace CppMcpServer {

/**
 * @brief Standard I/O implementation of the Transport interface (MCP stdio
 * transport).
 *
 * Internal/private transport: callers never name this type directly; it is the
 * default and is selected when `ServerCreateInfo::transportKind` equals
 * `CppMcp::TransportKind::Stdio`. Reads JSON-RPC messages from stdin and
 * writes them to stdout, one newline-delimited message per line; messages MUST
 * NOT contain embedded newlines (basic/transports.md, stdio).
 *
 * Stateless model (SEP-2567/2575): no sessions, no JSON-RPC batches. stdio has
 * a single output stream, so `sendMessage`'s `stream_key` is ignored; inline
 * responses, progress, and `subscriptions/listen` notifications all share
 * stdout.
 */
class StdioTransport : public Transport {
 public:
  StdioTransport();
  ~StdioTransport() override;

  /**
   * @brief Sends a JSON-RPC message to standard output.
   * @param stream_key Stream identifier. Ignored for STDIO (single stream).
   * @param message_jsonObj The serialized JSON-RPC message object.
   */
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override;

  /**
   * @brief Starts reading from standard input.
   *
   * This method blocks and processes lines until EOF is reached.
   */
  void start() override;

 private:
  void requestStop() override;
  // Dispatches one complete, non-empty JSON-RPC line read from stdin.
  void processStdinLine(const std::string &line);

  // Holds bytes read through the native StdinReader strategy that have not yet
  // been consumed as a full line.
  std::string stdin_buffer_;
  bool discarding_oversized_line_ = false;
  std::atomic<bool> stopping_{false};

  std::mutex cout_mutex_;
  std::unique_ptr<CppMcp::StdinReader> stdin_reader_;
};

}  // namespace CppMcpServer
