// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "NotePrompts.h"

#include "server/helper/CompletionHelper.h"
#include "server/helper/PromptHelper.h"

#include <string>
#include <vector>

namespace NotesServerExample {

// SummarizeNotesPrompt
// ============================================================================

CppMcpServer::Prompt::Params SummarizeNotesPrompt::makeParams() {
  CppMcpServer::Prompt::Params params;
  params.name = "summarize_notes";
  params.description = "Produce a prompt that asks a model to summarize notes.";

  // Prompt arguments are declared once, up front, in Params.arguments.
  CppMcpServer::Prompt::PromptArgument style;
  style.name = "style";
  style.description = "Summary style: brief, detailed, or bullets.";
  style.required = false;
  params.arguments.push_back(std::move(style));
  return params;
}

SummarizeNotesPrompt::SummarizeNotesPrompt(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Prompt(makeParams()), store_(std::move(store)) {}

std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
SummarizeNotesPrompt::get(const CppMcp::InputContext &ctx,
                          const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  const auto style_argument = arguments.find("style");
  const std::string style = style_argument == arguments.end()
                                ? std::string("brief")
                                : style_argument->second;

  std::string text = "Summarize the following notes (" + style + " style):\n";
  for (const Note &note : store_->list()) {
    text += "- " + note.title + "\n";
  }

  // Equivalent without PromptHelper:
  // CppMcp::GetPromptResult result;
  // result.description = "Summarize stored notes";
  // result.messages.push_back(CppMcp::PromptMessage{
  //     CppMcp::MessageRole::User,
  //     CppMcp::ContentBlock::makeText(std::move(text))});
  // return result;
  // The typed result serializes to:
  // {"resultType":"complete","description":"Summarize stored notes",
  //  "messages":[{"role":"user",
  //               "content":{"type":"text","text":"<text>"}}]}
  return CppMcpServer::PromptHelper::textResult(
      CppMcp::MessageRole::User, std::move(text),
      std::string("Summarize stored notes"));
}

// StyleCompletionProvider
// ============================================================================

StyleCompletionProvider::StyleCompletionProvider()
    : CppMcpServer::CompletionProvider(makeParams()) {}

CppMcpServer::CompletionProvider::Params StyleCompletionProvider::makeParams() {
  // A completion provider is bound to a reference: its `name` is the prompt
  // name (or resource-template URI) it completes, selected by `kind`.
  CppMcpServer::CompletionProvider::Params params;
  params.kind = CppMcp::CompletionRefKind::Prompt;
  params.name = "summarize_notes";
  params.description = "Suggested summary styles.";
  return params;
}

CppMcp::CompletionResult StyleCompletionProvider::complete(
    const std::string &principal_key, const std::string &argument_name,
    const std::string &argument_value,
    const std::map<std::string, std::string> &context_arguments) {
  (void)principal_key;
  (void)context_arguments;
  if (argument_name == "style") {
    // Equivalent without CompletionHelper: loop over the candidates, keep
    // values whose prefix matches argument_value, then set total/hasMore.
    // For prefix "b" this serializes to:
    // {"resultType":"complete","completion":{
    //   "values":["brief","bullets"],"total":2,"hasMore":false}}
    return CppMcpServer::CompletionHelper::prefixMatches(
        {"brief", "detailed", "bullets"}, argument_value);
  }
  return CppMcp::CompletionResult();
}

}  // namespace NotesServerExample
