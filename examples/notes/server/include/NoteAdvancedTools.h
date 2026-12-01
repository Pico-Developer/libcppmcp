// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

#include "NoteStore.h"

#include <memory>

namespace NotesServerExample {

/**
 * @brief `export_notes` — a longer job that supports either inline progress or
 * task execution.
 *
 * In ordinary request mode, a client-supplied `progressToken` lets the Tool
 * emit `notifications/progress` as it walks the notes. Because it declares
 * `taskSupport = Optional`, a tasks-capable client can instead run it as a
 * background task and observe status through the Task APIs. Task execution
 * does not emit progress or logging notifications.
 */
class ExportNotesTool final : public CppMcpServer::Tool {
 public:
  explicit ExportNotesTool(std::shared_ptr<NoteStore> store);

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

/**
 * @brief `ai_summarize` — asks the client to run a model, using MRTR.
 *
 * A server never calls the model directly. Instead it returns an
 * `input_required` result asking the client to perform `sampling/createMessage`
 * and retry. On retry, the fulfilled sampling result arrives in the
 * InputContext and the tool returns the final text.
 */
class AiSummarizeTool final : public CppMcpServer::Tool {
 public:
  explicit AiSummarizeTool(std::shared_ptr<NoteStore> store);

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

}  // namespace NotesServerExample
