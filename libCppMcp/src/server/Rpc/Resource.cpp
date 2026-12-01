// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/Resource.h"

#include "private/server/Rpc/MCPJsonValidation.h"

#include <utility>

namespace CppMcpServer {

class Resource::Impl {
 public:
  explicit Impl(Resource::Params &params)
      : uri_(std::move(params.uri)),
        mime_type_(std::move(params.mimeType)),
        annotations_(std::move(params.annotations)),
        size_(params.size) {}

  const std::string &getUri() const { return uri_; }
  const std::string &getMimeType() const { return mime_type_; }
  const CppMcp::Annotations &getAnnotations() const { return annotations_; }
  std::optional<uint64_t> getSize() const { return size_; }

 private:
  // title/icons/_meta live on RpcBase.
  std::string uri_;
  std::string mime_type_;
  CppMcp::Annotations annotations_;
  std::optional<uint64_t> size_;
};

Resource::Resource(Params params)
    : RpcBase(std::move(params)), impl_(std::make_unique<Impl>(params)) {}

Resource::~Resource() = default;

const std::string &Resource::getUri() const { return impl_->getUri(); }
const std::string &Resource::getMimeType() const {
  return impl_->getMimeType();
}
const CppMcp::Annotations &Resource::getAnnotations() const {
  return impl_->getAnnotations();
}
std::optional<uint64_t> Resource::getSize() const { return impl_->getSize(); }

bool Resource::notifyUpdated() const {
  return !getUri().empty() && emitResourceUpdated(getUri());
}

}  // namespace CppMcpServer
