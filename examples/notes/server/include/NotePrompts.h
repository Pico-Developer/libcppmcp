// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/CompletionProvider.h"
#include "server/Rpc/Prompt.h"

#include "NoteStore.h"

#include <map>
#include <memory>
#include <string>

namespace NotesServerExample {

/**
 * @brief `summarize_notes` — a reusable prompt template.
 *
 * A Prompt returns ready-to-use conversation messages for the client to send
 * to a model. This one takes an optional `style` argument and injects every
 * stored note's title into the message text.
 */
class SummarizeNotesPrompt final : public CppMcpServer::Prompt {
 public:
  explicit SummarizeNotesPrompt(std::shared_ptr<NoteStore> store);

  std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult> get(
      const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) override;

 private:
  static CppMcpServer::Prompt::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

/**
 * @brief Suggests values for the summarize_notes `style` argument.
 *
 * A CompletionProvider answers `completion/complete`. It is bound to a prompt
 * name (here, "summarize_notes") and returns candidate values as the user
 * types.
 */
class StyleCompletionProvider final : public CppMcpServer::CompletionProvider {
 public:
  StyleCompletionProvider();

  CppMcp::CompletionResult complete(
      const std::string &principal_key, const std::string &argument_name,
      const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments) override;

 private:
  static CppMcpServer::CompletionProvider::Params makeParams();
};

}  // namespace NotesServerExample
