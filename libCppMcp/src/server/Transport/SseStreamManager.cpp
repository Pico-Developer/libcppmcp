// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/SseStreamManager.h"

namespace CppMcpServer {

SseStreamManager::SseStreamManager() = default;

SseStreamManager::~SseStreamManager() { shutdown(); }

std::string SseStreamManager::buildEvent(const std::string &payload) {
  std::string evt;
  evt.reserve(payload.size() + 64);
  evt += "event: message\n";
  // Manual line splitting preserves all empty lines including trailing
  // newlines, which std::getline drops. Required for correct SSE round-tripping
  // of arbitrary JSON payloads that may contain newlines.
  size_t pos = 0;
  while (pos <= payload.size()) {
    size_t end = payload.find('\n', pos);
    std::string line;
    if (end == std::string::npos) {
      line = payload.substr(pos);
      pos = payload.size() + 1;
    } else {
      line = payload.substr(pos, end - pos);
      pos = end + 1;
    }
    // Strip trailing \r for CRLF line endings
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    evt += "data: ";
    evt += line;
    evt += "\n";
  }
  evt += "\n";
  return evt;
}

std::shared_ptr<SseStreamManager::Sink> SseStreamManager::registerSink(
    const std::string &stream_key, std::ostream &out) {
  auto sink = registerPendingSink(stream_key);
  (void)attachSink(sink, out);
  return sink;
}

std::shared_ptr<SseStreamManager::Sink> SseStreamManager::registerPendingSink(
    const std::string &stream_key) {
  auto sink = std::make_shared<Sink>();
  {
    std::lock_guard<std::mutex> lk(sink->mu);
    sink->stream_key = stream_key;
    sink->closed = false;
  }
  std::shared_ptr<Sink> replaced;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (stopping_.load()) {
      sink->closed = true;
      return sink;
    }
    auto existing = sinks_.find(stream_key);
    replaced = existing == sinks_.end() ? nullptr : existing->second;
    sinks_[stream_key] = sink;
  }
  if (replaced) {
    closeSinkState(replaced);
  }
  return sink;
}

bool SseStreamManager::attachSink(const std::shared_ptr<Sink> &sink,
                                  std::ostream &out) {
  if (!sink) {
    return false;
  }

  // Hold write_mu while switching from buffered to live delivery. A racing
  // routeMessage may enqueue before this lock or wait until all buffered frames
  // are flushed, so FIFO order (especially acknowledgement-first) is preserved.
  std::lock_guard<std::mutex> write_lock(sink->write_mu);
  std::vector<std::string> pending;
  {
    std::lock_guard<std::mutex> lock(sink->mu);
    if (sink->closed) {
      return false;
    }
    sink->out = &out;
    pending.swap(sink->pending_payloads);
  }
  for (const std::string &payload : pending) {
    try {
      out << buildEvent(payload);
      out.flush();
    } catch (...) {
      {
        std::lock_guard<std::mutex> lock(sink->mu);
        sink->out = nullptr;
        sink->closed = true;
      }
      sink->cv.notify_all();
      return false;
    }
  }
  return true;
}

bool SseStreamManager::routeMessage(const std::string &stream_key,
                                    const std::string &payload) {
  std::shared_ptr<Sink> sink;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sinks_.find(stream_key);
    if (it != sinks_.end()) {
      sink = it->second;
    }
  }
  if (!sink) {
    return false;
  }

  // Snapshot the target stream under the short state lock, then release it
  // before the potentially blocking socket write.
  const std::string evt = buildEvent(payload);
  // Serialize the write itself on write_mu (NOT sink->mu) so a stalled client
  // socket cannot block threads that only touch sink state (close, keepalive
  // bookkeeping, id allocation).
  std::lock_guard<std::mutex> write_lk(sink->write_mu);
  std::ostream *out = nullptr;
  {
    std::lock_guard<std::mutex> lk(sink->mu);
    if (sink->closed) {
      return false;
    }
    if (sink->out == nullptr) {
      sink->pending_payloads.push_back(payload);
      return true;
    }
    out = sink->out;
  }
  try {
    (*out) << evt;
    out->flush();
  } catch (...) {
    {
      std::lock_guard<std::mutex> lock(sink->mu);
      sink->out = nullptr;
      sink->closed = true;
    }
    sink->cv.notify_all();
    return false;
  }
  return true;
}

void SseStreamManager::closeStream(const std::string &stream_key) {
  closeSinkIfMatch(stream_key, nullptr);
}

void SseStreamManager::closeSinkIfMatch(const std::string &stream_key,
                                        const std::shared_ptr<Sink> &expected) {
  std::shared_ptr<Sink> sink;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sinks_.find(stream_key);
    if (it != sinks_.end() && (!expected || it->second == expected)) {
      sink = it->second;
      sinks_.erase(it);
    }
  }
  if (sink) {
    closeSinkState(sink);
  }
}

bool SseStreamManager::stopping() const { return stopping_.load(); }

void SseStreamManager::shutdown() {
  stopping_.store(true);
  std::vector<std::shared_ptr<Sink>> sinks;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto &kv : sinks_) {
      sinks.push_back(kv.second);
    }
    sinks_.clear();
  }
  for (const auto &sink : sinks) {
    closeSinkState(sink);
  }
}

void SseStreamManager::closeSinkState(const std::shared_ptr<Sink> &sink) {
  if (!sink) {
    return;
  }
  {
    std::lock_guard<std::mutex> write_lock(sink->write_mu);
    std::lock_guard<std::mutex> lock(sink->mu);
    sink->out = nullptr;
    sink->closed = true;
  }
  sink->cv.notify_all();
}

}  // namespace CppMcpServer
