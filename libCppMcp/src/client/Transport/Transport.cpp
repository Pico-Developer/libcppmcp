// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/Transport/Transport.h"

#include <mutex>
#include <utility>

namespace CppMcpClient {

class Transport::Impl {
 public:
  void setMessageHandler(MessageHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    message_handler_ = std::move(handler);
  }

  void dispatchMessage(
      std::string_view message_jsonObj,
      const std::optional<CppMcp::RequestId> &request_id) const {
    MessageHandler handler;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      handler = message_handler_;
    }
    if (handler) {
      handler(message_jsonObj, request_id);
    }
  }

 private:
  mutable std::mutex mutex_;
  MessageHandler message_handler_;
};

Transport::Transport() : impl_(std::make_unique<Impl>()) {}

Transport::~Transport() = default;

bool Transport::cancelRequest(const CppMcp::RequestId &request_id) {
  (void)request_id;
  return false;
}

void Transport::updateToolDefinitions(
    const std::vector<CppMcp::ToolDefinition> &tools) {
  (void)tools;
}

void Transport::setMessageHandler(MessageHandler handler) {
  impl_->setMessageHandler(std::move(handler));
}

void Transport::dispatchMessage(
    std::string_view message_jsonObj,
    const std::optional<CppMcp::RequestId> &request_id) const {
  impl_->dispatchMessage(message_jsonObj, request_id);
}

}  // namespace CppMcpClient
