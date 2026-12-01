// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Owns Streamable HTTP SSE streams keyed by stream key (stateless
 * model).
 *
 * In the stateless protocol (SEP-2567/2575) there are no sessions and no
 * resumability. A stream key is either a JSON-RPC request id (the inline
 * response stream for one POST, carrying progress/notifications and the final
 * result) or a `subscriptions/listen` subscription id (a long-lived
 * notification stream). Each open stream has exactly one sink; messages routed
 * to a stream key are written to that sink as SSE frames.
 */
class SseStreamManager {
 public:
  struct Sink {
    // `mu` guards the sink's state fields below (short critical sections only).
    std::mutex mu;
    std::condition_variable cv;
    std::ostream *out = nullptr;
    std::string stream_key;
    bool closed = false;
    std::vector<std::string> pending_payloads;
    // `write_mu` serializes the actual (potentially blocking) socket writes so
    // a slow/half-open client cannot stall threads that only need to read or
    // update the sink's state under `mu`. Lock order: never hold `mu` while
    // holding `write_mu`.
    std::mutex write_mu;
  };

  SseStreamManager();
  ~SseStreamManager();

  // ----- SSE wire format helper (pure) -----
  static std::string buildEvent(const std::string &payload);

  // ----- Sink registry -----
  // Registers a sink before its HTTP response stream is committed. Messages
  // routed to it are buffered until attachSink() supplies the output stream.
  std::shared_ptr<Sink> registerPendingSink(const std::string &stream_key);
  // Creates a sink bound to `out` for the given stream key and registers it.
  std::shared_ptr<Sink> registerSink(const std::string &stream_key,
                                     std::ostream &out);
  // Attaches an output stream and flushes buffered messages in FIFO order.
  bool attachSink(const std::shared_ptr<Sink> &sink, std::ostream &out);

  // ----- Routing -----
  // Writes a server message payload to the stream's sink as an SSE frame.
  // Returns false if no live sink exists for the stream key.
  bool routeMessage(const std::string &stream_key, const std::string &payload);

  // ----- Lifecycle -----
  // Closes the sink for a stream key (wakes the blocked POST handler).
  void closeStream(const std::string &stream_key);
  // Closes a specific sink if it is still the registered one for the key.
  void closeSinkIfMatch(const std::string &stream_key,
                        const std::shared_ptr<Sink> &expected);
  bool stopping() const;
  void
  shutdown();  // close all sinks (without terminating the streams logically).

 private:
  static void closeSinkState(const std::shared_ptr<Sink> &sink);

  std::atomic<bool> stopping_{false};
  std::mutex mu_;
  std::map<std::string, std::shared_ptr<Sink>> sinks_;  // keyed by stream key
};

}  // namespace CppMcpServer
