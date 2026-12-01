// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/WireMethodHandler.h"

#include "private/common/MCPTypesJson.h"

#include "server/MCPServer.h"

#include <atomic>
#include <cassert>

namespace CppMcpServer {

class WireMethodHandler::Impl {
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

WireMethodHandler::WireMethodHandler(std::vector<std::string> method_names)
    : impl_(std::make_unique<Impl>(std::move(method_names))) {}

WireMethodHandler::~WireMethodHandler() = default;

const std::vector<std::string> &WireMethodHandler::methodNames()
    const noexcept {
  return impl_->methodNames();
}

bool WireMethodHandler::onNotificationCancelCall(
    const jsoncons::json &request_id) {
  (void)request_id;
  return false;
}

void WireMethodHandler::onStreamClosed(const std::string &stream_key) {
  (void)stream_key;
}

bool WireMethodHandler::sendNotification(const std::string &stream_key,
                                         const std::string &method,
                                         const jsoncons::json &params) const {
  if (!params.is_object()) {
    return false;
  }
  return impl_->getServer().sendNotification(stream_key, method,
                                             CppMcp::jsonObjFromJson(params));
}

bool WireMethodHandler::sendProgressNotification(
    const std::string &stream_key, const jsoncons::json &progress_token,
    double progress, double total, const std::string &message) const {
  const std::optional<CppMcp::ProgressToken> converted =
      CppMcp::progressTokenFromJson(progress_token);
  return converted.has_value() &&
         impl_->getServer().sendProgressNotification(stream_key, *converted,
                                                     progress, total, message);
}

bool WireMethodHandler::notifyResourceUpdated(const std::string &uri) const {
  return impl_->getServer().notifyResourceUpdated(uri);
}

bool WireMethodHandler::bindServer(MCPServer *server) {
  return impl_->bindServer(server);
}

MCPServer &WireMethodHandler::server() { return impl_->getServer(); }

const MCPServer &WireMethodHandler::server() const {
  return impl_->getServer();
}

MCPServer &WireMethodHandler::getServer() { return impl_->getServer(); }

const MCPServer &WireMethodHandler::getServer() const {
  return impl_->getServer();
}

void WireMethodHandler::broadcastListChanged(const std::string &capability_key,
                                             CppMcp::MethodNames method) {
  impl_->getServer().broadcastNotification(capability_key,
                                           CppMcp::toString(method));
}

}  // namespace CppMcpServer
