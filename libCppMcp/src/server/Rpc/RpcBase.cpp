// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/RpcBase.h"

#include "private/common/MCPTypesJson.h"
#include "private/server/Rpc/MCPJsonValidation.h"

#include "server/MCPServer.h"

#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace CppMcpServer {

class RpcBase::Impl {
 public:
  explicit Impl(RpcBase::Param metadata) : metadata_(std::move(metadata)) {
    for (const CppMcp::Icon &icon : metadata_.icons) {
      if (!CppMcp::iconToJson(icon).has_value()) {
        throw std::invalid_argument(
            "RpcBase::Param.icons contains an invalid icon");
      }
    }

    if (metadata_.meta_jsonObj.has_value()) {
      const std::optional<jsoncons::json> converted =
          CppMcp::jsonObjToJson(*metadata_.meta_jsonObj);
      if (!converted.has_value()) {
        throw std::invalid_argument(
            "RpcBase::Param.meta_jsonObj must contain one JSON object");
      }
      for (const auto &member : converted->object_range()) {
        const std::string &key(member.key());
        if (!CppMcp::isValidMetaKey(key) || isReservedMetaPrefix(key)) {
          throw std::invalid_argument(
              "RpcBase::Param.meta_jsonObj contains an invalid or reserved "
              "key");
        }
      }
    }
  }

  const std::string &getName() const { return metadata_.name; }
  const std::string &getDescription() const { return metadata_.description; }
  const std::string &getTitle() const { return metadata_.title; }
  const std::vector<CppMcp::Icon> &getIcons() const { return metadata_.icons; }
  const std::optional<std::string> &getMetaJsonObj() const {
    return metadata_.meta_jsonObj;
  }
  const std::optional<RateLimitRule> &getRateLimitRule() const {
    return metadata_.rateLimitRule;
  }

  bool bindServer(MCPServer *server) {
    std::lock_guard<std::mutex> lock(server_mutex_);
    if (server == nullptr) {
      if (server_bindings_ > 0) {
        --server_bindings_;
      }
      if (server_bindings_ == 0) {
        server_ = nullptr;
      }
      return true;
    }
    if (server_ != nullptr && server_ != server) {
      return false;
    }
    server_ = server;
    ++server_bindings_;
    return true;
  }
  MCPServer *server() const {
    std::lock_guard<std::mutex> lock(server_mutex_);
    return server_;
  }

  bool sendProgress(const CppMcp::InputContext &context, double progress,
                    double total, const std::string &message) const {
    MCPServer *server = this->server();
    return server != nullptr && context.progressToken.has_value() &&
           server->sendProgressNotification(context.streamKey,
                                            *context.progressToken, progress,
                                            total, message);
  }

  bool sendNotification(const CppMcp::InputContext &context,
                        const std::string &method,
                        const std::string &params_jsonObj) const {
    MCPServer *server = this->server();
    return server != nullptr &&
           server->sendNotification(context.streamKey, method, params_jsonObj);
  }

  bool notifyResourceUpdated(const std::string &uri) const {
    MCPServer *server = this->server();
    return server != nullptr && server->notifyResourceUpdated(uri);
  }

 private:
  RpcBase::Param metadata_;
  mutable std::mutex server_mutex_;
  MCPServer *server_ = nullptr;
  std::size_t server_bindings_ = 0;
};

RpcBase::RpcBase(RpcBase::Param metadata)
    : impl_(std::make_unique<Impl>(std::move(metadata))) {}

RpcBase::~RpcBase() = default;

const std::string &RpcBase::getName() const { return impl_->getName(); }
const std::string &RpcBase::getDescription() const {
  return impl_->getDescription();
}

const std::string &RpcBase::getTitle() const { return impl_->getTitle(); }
const std::vector<CppMcp::Icon> &RpcBase::getIcons() const {
  return impl_->getIcons();
}
const std::optional<std::string> &RpcBase::getMetaJsonObj() const {
  return impl_->getMetaJsonObj();
}

const std::optional<RateLimitRule> &RpcBase::getRateLimitRule() const {
  return impl_->getRateLimitRule();
}

bool RpcBase::bindServer(MCPServer *server) {
  return impl_->bindServer(server);
}

bool RpcBase::sendProgress(const CppMcp::InputContext &context, double progress,
                           double total, const std::string &message) const {
  return impl_->sendProgress(context, progress, total, message);
}

bool RpcBase::sendNotification(const CppMcp::InputContext &context,
                               const std::string &method,
                               const std::string &params_jsonObj) const {
  return impl_->sendNotification(context, method, params_jsonObj);
}

bool RpcBase::emitResourceUpdated(const std::string &uri) const {
  return impl_->notifyResourceUpdated(uri);
}

}  // namespace CppMcpServer
