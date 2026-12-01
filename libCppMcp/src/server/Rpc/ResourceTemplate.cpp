// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/ResourceTemplate.h"

#include "private/server/Rpc/MCPJsonValidation.h"

#include <utility>

namespace CppMcpServer {

class ResourceTemplate::Impl {
 public:
  explicit Impl(ResourceTemplate::Params &params)
      : uri_template_(std::move(params.uriTemplate)),
        mime_type_(std::move(params.mimeType)),
        annotations_(std::move(params.annotations)) {}

  const std::string &getUriTemplate() const { return uri_template_; }
  const std::string &getMimeType() const { return mime_type_; }
  const CppMcp::Annotations &getAnnotations() const { return annotations_; }

 private:
  // title/icons/_meta live on RpcBase.
  std::string uri_template_;
  std::string mime_type_;
  CppMcp::Annotations annotations_;
};

ResourceTemplate::ResourceTemplate(Params params)
    : RpcBase(std::move(params)), impl_(std::make_unique<Impl>(params)) {}

ResourceTemplate::~ResourceTemplate() = default;

const std::string &ResourceTemplate::getUriTemplate() const {
  return impl_->getUriTemplate();
}
const std::string &ResourceTemplate::getMimeType() const {
  return impl_->getMimeType();
}
const CppMcp::Annotations &ResourceTemplate::getAnnotations() const {
  return impl_->getAnnotations();
}

}  // namespace CppMcpServer
