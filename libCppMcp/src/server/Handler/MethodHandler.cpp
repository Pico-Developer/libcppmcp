// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Handler/MethodHandler.h"

#include "server/MCPServer.h"

#include <atomic>
#include <cassert>

namespace CppMcpServer {

class MethodHandler::Impl {
 public:
  explicit Impl(std::vector<std::string> method_names)
      : method_names_(std::move(method_names)) {}

  const std::vector<std::string> &methodNames() const noexcept {
    return method_names_;
  }

  MCPServer &getServer() {
    MCPServer *server = server_.load();
    assert(server != nullptr);
    return *server;
  }

  const MCPServer &getServer() const {
    MCPServer *server = server_.load();
    assert(server != nullptr);
    return *server;
  }

  bool bindServer(MCPServer *server) {
    MCPServer *expected = server_.load();
    for (;;) {
      if (server != nullptr && expected != nullptr && expected != server) {
        return false;
      }
      if (server_.compare_exchange_weak(expected, server)) {
        return true;
      }
    }
  }

 private:
  std::atomic<MCPServer *> server_{nullptr};
  std::vector<std::string> method_names_;
};

MethodHandler::MethodHandler(std::vector<std::string> method_names)
    : impl_(std::make_unique<Impl>(std::move(method_names))) {}

MethodHandler::~MethodHandler() = default;

bool MethodHandler::onNotificationCancelCall(
    const CppMcp::RequestId &request_id) {
  (void)request_id;
  return false;
}

void MethodHandler::onStreamClosed(const std::string &stream_key) {
  (void)stream_key;
}

const std::vector<std::string> &MethodHandler::methodNames() const noexcept {
  return impl_->methodNames();
}

MCPServer &MethodHandler::getServer() { return impl_->getServer(); }

const MCPServer &MethodHandler::getServer() const { return impl_->getServer(); }

bool MethodHandler::bindServer(MCPServer *s) { return impl_->bindServer(s); }

bool MethodHandler::sendNotification(const std::string &stream_key,
                                     const std::string &method,
                                     const std::string &params_jsonObj) const {
  return impl_->getServer().sendNotification(stream_key, method,
                                             params_jsonObj);
}

bool MethodHandler::sendProgressNotification(
    const std::string &stream_key, const CppMcp::ProgressToken &progress_token,
    double progress, double total, const std::string &message) const {
  return impl_->getServer().sendProgressNotification(stream_key, progress_token,
                                                     progress, total, message);
}

bool MethodHandler::notifyResourceUpdated(const std::string &uri) const {
  return impl_->getServer().notifyResourceUpdated(uri);
}

bool MethodHandler::sendLogMessage(const RequestContext &context,
                                   CppMcp::LogLevel level,
                                   const std::string &logger,
                                   const std::string &data_jsonval) const {
  return impl_->getServer().sendLogMessage(context, level, logger,
                                           data_jsonval);
}

}  // namespace CppMcpServer
