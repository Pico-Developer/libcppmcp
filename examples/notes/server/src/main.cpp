// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/MCPServer.h"

#include "NoteAdvancedTools.h"
#include "NotePrompts.h"
#include "NoteResources.h"
#include "NoteStore.h"
#include "NoteTools.h"

#include <cstdlib>
#include <memory>
#include <string>

// Notes server — the complete example that the server user guide builds up to.
//
// Every capability here is introduced one chapter at a time in
// docs/server/user. This main() is the capstone: it wires the shared NoteStore
// into each Tool, Resource, Prompt, and Completion provider, then starts the
// transport.

int main(int argc, char **argv) {
  // 1. Describe the server up front in a ServerCreateInfo (identity, transport,
  //    and discovery metadata are all fixed at construction).
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "notes-server";
  info.implementation.version = "1.0.0";
  info.implementation.title = "Notes Server";
  info.instructions =
      "Use add_note/delete_note to manage notes, resources to read them, and "
      "summarize_notes to build a summary prompt.";

  // Pick a transport from the command line (stdio by default, or HTTP).
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
    } else if (arg == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
    } else if (arg == "--port" && i + 1 < argc) {
      info.port = std::atoi(argv[++i]);
    }
  }

  // 2. One shared, thread-safe store backs every capability.
  auto store = std::make_shared<NotesServerExample::NoteStore>();

  // 3. Create the server from the create-info.
  CppMcpServer::MCPServer server(std::move(info));

  // 4. Register every capability with the same server.registerObject(...): the
  //    concrete type routes to the right surface automatically.
  server.registerObject(
      std::make_shared<NotesServerExample::AddNoteTool>(store));
  server.registerObject(
      std::make_shared<NotesServerExample::DeleteNoteTool>(store));
  server.registerObject(
      std::make_shared<NotesServerExample::ExportNotesTool>(store));
  server.registerObject(
      std::make_shared<NotesServerExample::AiSummarizeTool>(store));

  // Resources: a dynamic provider + a URI template.
  server.registerObject(
      std::make_shared<NotesServerExample::NoteResourceProvider>(store));
  server.registerObject(
      std::make_shared<NotesServerExample::NoteResourceTemplate>());

  // A Prompt and its argument completion provider.
  server.registerObject(
      std::make_shared<NotesServerExample::SummarizeNotesPrompt>(store));
  server.registerObject(
      std::make_shared<NotesServerExample::StyleCompletionProvider>());

  // 5. (Optional) Turn on rate limiting so one client cannot flood the server.
  //    This mirrors the rate-limiting chapter; leave disabled by default.
  //    server.rateLimiter().setEnabled(true);

  // 6. Run the transport loop (blocks).
  server.start();
  return 0;
}
