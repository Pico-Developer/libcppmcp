// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Tool.h"

#include "NoteStore.h"

#include <memory>

namespace NotesServerExample {

/**
 * @brief `add_note` — creates a note and returns its id.
 *
 * This is the smallest useful Tool: it has an input schema (title + body),
 * performs an action (writes to the NoteStore), and returns a structured
 * result. It is the first thing the getting-started and tools chapters build.
 */
class AddNoteTool final : public CppMcpServer::Tool {
 public:
  explicit AddNoteTool(std::shared_ptr<NoteStore> store);

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

/**
 * @brief `delete_note` — removes a note by id.
 *
 * Demonstrates the difference between a protocol error and a tool-level error:
 * a missing `id` argument would be schema-rejected, but deleting an id that
 * does not exist is a normal domain outcome reported with `isError: true`.
 */
class DeleteNoteTool final : public CppMcpServer::Tool {
 public:
  explicit DeleteNoteTool(std::shared_ptr<NoteStore> store);

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override;

 private:
  static CppMcpServer::Tool::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

}  // namespace NotesServerExample
