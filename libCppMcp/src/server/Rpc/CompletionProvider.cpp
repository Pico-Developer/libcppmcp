// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/CompletionProvider.h"

#include <utility>

namespace CppMcpServer {

class CompletionProvider::Impl {
 public:
  Impl(CppMcp::CompletionRefKind kind, std::string reference)
      : kind_(kind), reference_(std::move(reference)) {}

  CppMcp::CompletionRefKind getRefKind() const { return kind_; }
  const std::string &getReference() const { return reference_; }

  static std::string objectKey(CppMcp::CompletionRefKind kind,
                               const std::string &ref_value) {
    return ref_value.empty()
               ? std::string()
               : std::string(CppMcp::toString(kind)) + ":" + ref_value;
  }
  static std::string objectKey(const CompletionProvider &provider) {
    return objectKey(provider.getRefKind(), provider.getReference());
  }

 private:
  CppMcp::CompletionRefKind kind_ = CppMcp::CompletionRefKind::Prompt;
  std::string reference_;
};

CompletionProvider::CompletionProvider(Params params)
    // The reference value is carried as the base `name`, so registry lookups
    // and unregister-by-name work for both prompt- and resource-kind providers.
    : RpcBase(std::move(params)),
      impl_(std::make_unique<Impl>(params.kind, getName())) {}

CompletionProvider::~CompletionProvider() = default;

CppMcp::CompletionRefKind CompletionProvider::getRefKind() const {
  return impl_->getRefKind();
}
const std::string &CompletionProvider::getReference() const {
  return impl_->getReference();
}

std::string CompletionProvider::objectKey(CppMcp::CompletionRefKind kind,
                                          const std::string &ref_value) {
  return Impl::objectKey(kind, ref_value);
}

std::string CompletionProvider::objectKey(const CompletionProvider &provider) {
  return Impl::objectKey(provider);
}

}  // namespace CppMcpServer
