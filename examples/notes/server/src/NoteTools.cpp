// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "NoteTools.h"

#include "common/helper/JsonHelper.h"
#include "server/helper/ToolHelper.h"

#include <jsoncons/json.hpp>

namespace NotesServerExample {

namespace {
CppMcp::CallToolResult toolResult(const jsoncons::json &structured,
                                  std::string text, bool is_error = false) {
  CppMcp::CallToolResult result;
  CppMcp::ContentBlock content;
  content.value =
      CppMcp::TextContent{std::move(text), std::nullopt, std::nullopt};
  result.content.push_back(std::move(content));
  result.structuredContent_jsonval = structured.to_string();
  result.isError = is_error;
  return result;
}
}  // namespace

// AddNoteTool
// ============================================================================

CppMcpServer::Tool::Params AddNoteTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "add_note";
  params.description = "Create a note with a title and body. Returns the id.";

  CppMcpServer::ToolHelper::Property title;
  title.name = "title";
  title.description = "Note title.";
  title.required = true;
  CppMcpServer::ToolHelper::Property body;
  body.name = "body";
  body.description = "Optional note body.";

  // ToolHelper emits this equivalent raw JSON:
  // {"additionalProperties":false,"properties":{"body":{"description":
  // "Optional note body.","type":"string"},"title":{"description":
  // "Note title.","type":"string"}},"required":["title"],"type":"object"}
  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({title, body});
  return params;
}

AddNoteTool::AddNoteTool(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Tool(makeParams()), store_(std::move(store)) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
AddNoteTool::execute(const CppMcp::InputContext &ctx,
                     const std::string &arguments_jsonObj) {
  (void)ctx;
  // Alternative for larger inputs: parse arguments_jsonObj once with the
  // application's JSON library and read "title" and "body" from that DOM.
  // JsonHelper is convenient here because only two primitive fields are used.
  const std::string title =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "title")
          .value_or(std::string());
  const std::string body =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "body")
          .value_or(std::string());

  const std::string id = store_->add(title, body);

  jsoncons::json structured(jsoncons::json_object_arg);
  structured["id"] = id;
  return toolResult(structured, "Created " + id);
}

// DeleteNoteTool
// ============================================================================

CppMcpServer::Tool::Params DeleteNoteTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "delete_note";
  params.description = "Delete a note by id.";

  CppMcpServer::ToolHelper::Property id;
  id.name = "id";
  id.description = "Note id.";
  id.required = true;

  // ToolHelper emits this equivalent raw JSON:
  // {"additionalProperties":false,"properties":{"id":{"description":
  // "Note id.","type":"string"}},"required":["id"],"type":"object"}
  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({id});
  return params;
}

DeleteNoteTool::DeleteNoteTool(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Tool(makeParams()), store_(std::move(store)) {}

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
DeleteNoteTool::execute(const CppMcp::InputContext &ctx,
                        const std::string &arguments_jsonObj) {
  (void)ctx;
  // Raw-parser alternative:
  // const jsoncons::json arguments =
  //     jsoncons::json::parse(arguments_jsonObj);
  // const std::string id = arguments.at("id").as<std::string>();
  const std::string id =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "id")
          .value_or(std::string());

  jsoncons::json structured(jsoncons::json_object_arg);
  structured["id"] = id;

  if (!store_->remove(id)) {
    // The tool ran fine; the *operation* failed because there is no such note.
    // That is a domain error, so report it in-band with isError, not as a
    // JSON-RPC protocol error.
    structured["deleted"] = false;
    return toolResult(structured, "No note with id " + id, /*is_error=*/true);
  }

  structured["deleted"] = true;
  return toolResult(structured, "Deleted " + id);
}

}  // namespace NotesServerExample
