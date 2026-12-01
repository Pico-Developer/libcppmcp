// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/Prompt.h"

#include <utility>

namespace CppMcpServer {

class Prompt::Impl {
 public:
  explicit Impl(Prompt::Params &params)
      : arguments_(std::move(params.arguments)) {}

  const std::vector<Prompt::PromptArgument> &getArguments() const {
    return arguments_;
  }

 private:
  // title/icons/_meta live on RpcBase.
  std::vector<Prompt::PromptArgument> arguments_;
};

Prompt::Prompt(Params params)
    : RpcBase(std::move(params)), impl_(std::make_unique<Impl>(params)) {}

Prompt::~Prompt() = default;

const std::vector<Prompt::PromptArgument> &Prompt::getArguments() const {
  return impl_->getArguments();
}

}  // namespace CppMcpServer
