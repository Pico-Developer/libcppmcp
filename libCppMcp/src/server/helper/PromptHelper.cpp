// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/helper/PromptHelper.h"

#include <utility>

namespace CppMcpServer {

CppMcp::GetPromptResult PromptHelper::textResult(
    CppMcp::MessageRole role, std::string text,
    std::optional<std::string> description) {
  CppMcp::GetPromptResult result;
  result.description = std::move(description);
  result.messages.push_back(CppMcp::PromptMessage{
      role, CppMcp::ContentBlock::makeText(std::move(text))});
  return result;
}

}  // namespace CppMcpServer
