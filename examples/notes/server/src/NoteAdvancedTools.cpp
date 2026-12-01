// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "NoteAdvancedTools.h"

#include "common/MRTR.h"
#include "server/helper/InputContextHelper.h"
#include "server/helper/ToolHelper.h"

#include <jsoncons/json.hpp>
#include <string>
#include <vector>

namespace NotesServerExample {

namespace {
CppMcp::CallToolResult toolResult(const jsoncons::json &structured,
                                  std::string text) {
  CppMcp::CallToolResult result;
  CppMcp::ContentBlock content;
  content.value =
      CppMcp::TextContent{std::move(text), std::nullopt, std::nullopt};
  result.content.push_back(std::move(content));
  result.structuredContent_jsonval = structured.to_string();
  return result;
}
}  // namespace

// ExportNotesTool
// ============================================================================

CppMcpServer::Tool::Params ExportNotesTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "export_notes";
  params.description = "Export all notes as text, reporting progress.";
  // ToolHelper emits this raw schema:
  // {"additionalProperties":false,"properties":{},"type":"object"}
  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
  // Opt into tasks: a tasks-capable client may run this as a background task.
  params.taskSupport = CppMcp::TaskSupport::Optional;
  return params;
}

ExportNotesTool::ExportNotesTool(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Tool(makeParams()), store_(std::move(store)) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ExportNotesTool::execute(const CppMcp::InputContext &ctx,
                         const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  const std::vector<Note> notes = store_->list();

  std::string out;
  const double total = static_cast<double>(notes.size());
  double done = 0.0;
  for (const Note &note : notes) {
    out += note.title + ": " + note.body + "\n";
    done += 1.0;
    // Ordinary calls can carry a progressToken in request `_meta`.
    // Task workers have no progress token because task state is reported
    // through tasks/get and notifications/tasks, so this is a no-op there.
    sendProgress(ctx, done, total, "Exporting notes");
  }

  jsoncons::json structured(jsoncons::json_object_arg);
  structured["count"] = notes.size();
  structured["text"] = out;
  return toolResult(structured, out.empty() ? "(no notes)" : out);
}

// AiSummarizeTool
// ============================================================================

CppMcpServer::Tool::Params AiSummarizeTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "ai_summarize";
  params.description = "Summarize all notes by asking the client to sample.";
  // ToolHelper emits this raw schema:
  // {"additionalProperties":false,"properties":{},"type":"object"}
  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
  return params;
}

AiSummarizeTool::AiSummarizeTool(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Tool(makeParams()), store_(std::move(store)) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
AiSummarizeTool::execute(const CppMcp::InputContext &ctx,
                         const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  // Retry phase: the client has performed the sampling and sent the result
  // back under the same key we used ("summary").
  if (ctx.findInputResponseJsonObj("summary") != nullptr) {
    // Raw alternative:
    // const std::string *response_jsonObj =
    //     ctx.findInputResponseJsonObj("summary");
    // Then parse and validate the sampling result with the application JSON
    // library. InputContextHelper performs the canonical typed validation.
    // A valid raw sampling response looks like:
    // {"role":"assistant","content":{"type":"text","text":"<summary>"},
    //  "model":"<model>","stopReason":"endTurn"}
    const std::optional<CppMcp::CreateMessageResult> sampled =
        CppMcpServer::InputContextHelper::samplingResponse(ctx, "summary");
    jsoncons::json structured(jsoncons::json_object_arg);
    if (sampled.has_value()) {
      structured["summary"] =
          sampled->contents.empty()
              ? std::string()
              : sampled->contents.front().text().value_or(std::string());
    } else {
      structured["summary"] = "(could not read sampling result)";
    }
    return toolResult(structured, structured["summary"].as<std::string>());
  }

  // If the client cannot sample, degrade gracefully with a plain message
  // instead of asking for input it cannot provide.
  if (!ctx.clientCapabilities.supportsSampling()) {
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["summary"] = "Client cannot sample; no summary produced.";
    return toolResult(structured, structured["summary"].as<std::string>());
  }

  // First phase: build the notes text and ask the client to sample.
  std::string joined;
  for (const Note &note : store_->list()) {
    joined += "- " + note.title + "\n";
  }

  CppMcp::CreateMessageParams params;
  params.maxTokens = 200;
  params.systemPrompt = std::string("You summarize notes concisely.");
  CppMcp::SamplingMessage msg;
  msg.role = CppMcp::MessageRole::User;
  msg.contents.push_back(
      CppMcp::SamplingContent::makeText("Summarize:\n" + joined));
  params.messages.push_back(std::move(msg));

  // Returning this input_required result pauses the call; the framework sends
  // it to the client, which samples and retries with the answer.
  return CppMcp::requestSampling("summary", params, "summarize-notes");
}

}  // namespace NotesServerExample
