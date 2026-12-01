// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "AnalyzeOutputPrompt.h"

namespace McpShellServerExample {

namespace {
CppMcp::GetPromptResult textPromptResult(std::string description,
                                         std::string text) {
  CppMcp::GetPromptResult result;
  result.description = std::move(description);
  result.messages.push_back(
      CppMcp::PromptMessage{CppMcp::MessageRole::User,
                            CppMcp::ContentBlock::makeText(std::move(text))});
  return result;
}

CppMcpServer::Prompt::Params makeAnalyzeOutputParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "analyze_output";
  params.description = "Analyze the output of a recently executed bash command";

  CppMcpServer::Prompt::PromptArgument output_arg;
  output_arg.name = "output";
  output_arg.description =
      "The raw output string from the bash shell to analyze";
  output_arg.required = true;
  params.arguments.push_back(std::move(output_arg));
  return params;
}
}  // namespace

// AnalyzeOutputPrompt
// ============================================================================

AnalyzeOutputPrompt::AnalyzeOutputPrompt()
    : CppMcpServer::Prompt(makeAnalyzeOutputParams()) {}

// AnalyzeOutputPrompt::get
// ---------------------------------------------------------------------------

std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
AnalyzeOutputPrompt::get(const CppMcp::InputContext &ctx,
                         const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  const auto output_argument = arguments.find("output");
  const std::string output = output_argument == arguments.end()
                                 ? std::string()
                                 : output_argument->second;
  // After including "server/helper/PromptHelper.h",
  // PromptHelper::textResult(...) is the shorter alternative to
  // textPromptResult(...) below. This reference server keeps the manual
  // construction visible so readers can see the exact GetPromptResult shape.
  return textPromptResult(
      "Analyze bash shell output",
      "Please analyze the following bash output and explain any errors, "
      "interesting patterns, or summarize what happened:\n\n```\n" +
          output + "\n```");
}

}  // namespace McpShellServerExample
