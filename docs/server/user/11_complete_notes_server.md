# Chapter 11 — The Complete Notes Server

You have met every core server piece one chapter at a time. This chapter
assembles them so you can see the whole program at once. The complete, compiling
source is in
[`examples/notes/server/`](../../../examples/notes/server/); this chapter walks
the wiring.

---

## 1. The whole server on one page

```mermaid
flowchart TD
    Main["main()"] --> Store[("NoteStore<br/>shared, thread-safe")]
    Main --> Server["MCPServer<br/>notes-server 1.0.0"]

    subgraph Tools
        Add["AddNoteTool"]
        Del["DeleteNoteTool"]
        Exp["ExportNotesTool<br/>(inline progress or task)"]
        Ai["AiSummarizeTool<br/>(MRTR sampling)"]
    end
    subgraph Resources
        Prov["NoteResourceProvider"]
        Tmpl["NoteResourceTemplate<br/>note://{id}"]
    end
    subgraph Prompts
        Sum["SummarizeNotesPrompt"]
        Comp["StyleCompletionProvider"]
    end

    Server --> Tools
    Server --> Resources
    Server --> Prompts

    Add --> Store
    Del --> Store
    Exp --> Store
    Ai --> Store
    Prov --> Store
    Sum --> Store
```

Every capability points at the same `NoteStore`. The `MCPServer` owns the
transport and routing; you own the capabilities.

---

## 2. `main()` — wiring it together

Here is the full entry point
([`src/main.cpp`](../../../examples/notes/server/src/main.cpp)). It follows the exact
order you learned the pieces in.

```cpp
#include "server/MCPServer.h"

#include "NoteAdvancedTools.h"
#include "NotePrompts.h"
#include "NoteResources.h"
#include "NoteStore.h"
#include "NoteTools.h"

#include <cstdlib>
#include <memory>
#include <string>

int main(int argc, char **argv) {
  // 1. Describe the server up front in a ServerCreateInfo.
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
  //    server.rateLimiter().setEnabled(true);

  // 6. Run the transport loop (blocks).
  server.start();
  return 0;
}
```

The pattern for every capability is the same: `server.registerObject(std::make_shared<Y>(store))`.
The server reads each object's concrete type and files it under the right
surface — tool, resource, provider, template, prompt, or completion provider.
Discovery advertises only surfaces backed by registered objects:

- the first Tool adds `tools`;
- the first Resource, Resource Provider, or Resource Template adds `resources`;
- the first Prompt adds `prompts`;
- the first Completion Provider adds `completions`;
- the first task-capable Tool adds the `io.modelcontextprotocol/tasks`
  extension.

Registration also makes each surface *return your objects*: `tools/list` lists
your tools, `resources/list` lists your notes, `prompts/list` lists your prompt,
and `completion/complete` calls your provider.

---

## 3. The files, and where each was taught

| File | Contents | Taught in |
| --- | --- | --- |
| [`include/NoteStore.h`](../../../examples/notes/server/include/NoteStore.h) | thread-safe in-memory store | Chapter 02 |
| [`include/NoteTools.h`](../../../examples/notes/server/include/NoteTools.h) / [`src/NoteTools.cpp`](../../../examples/notes/server/src/NoteTools.cpp) | `add_note`, `delete_note` | Chapter 03 |
| [`include/NoteResources.h`](../../../examples/notes/server/include/NoteResources.h) / [`src/NoteResources.cpp`](../../../examples/notes/server/src/NoteResources.cpp) | resource, provider, template | Chapter 04 |
| [`include/NotePrompts.h`](../../../examples/notes/server/include/NotePrompts.h) / [`src/NotePrompts.cpp`](../../../examples/notes/server/src/NotePrompts.cpp) | prompt + completion | Chapter 05 |
| [`include/NoteAdvancedTools.h`](../../../examples/notes/server/include/NoteAdvancedTools.h) / [`src/NoteAdvancedTools.cpp`](../../../examples/notes/server/src/NoteAdvancedTools.cpp) | `export_notes` (inline progress or Task mode), `ai_summarize` (MRTR) | Chapters 06–07 |
| [`src/main.cpp`](../../../examples/notes/server/src/main.cpp) | wiring | this chapter |
| [`CMakeLists.txt`](../../../examples/notes/server/CMakeLists.txt) | build config | Chapter 10 |

---

## 4. Where the optional helpers appear

The same Notes source also demonstrates the optional helpers introduced in
[Chapter 13](13_server_helpers.md):

| Helper | Notes usage |
| --- | --- |
| `ToolHelper` | Builds `add_note`, `delete_note`, and no-argument Tool schemas. |
| `JsonHelper` | Extracts the simple `title`, `body`, and `id` Tool arguments. |
| `InputContextHelper` | Parses the typed sampling response on the `ai_summarize` retry. |
| `PromptHelper` | Builds the one-message `summarize_notes` Prompt result. |
| `ResourceHelper` | Builds the one-text-content note Resource result with cache hints. |
| `CompletionHelper` | Filters `style` candidates by the user's prefix. |

These helpers remove common setup code but do not change registration, dispatch,
or wire behavior. The example still uses its chosen JSON library for dynamic
`structuredContent`.

---

## 5. Build and run it

```bash
cmake -S . -B build/release -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/release --target notes_server --parallel 8
./build/release/server_notes/notes_server --stdio
```

Then drive it with the by-hand JSON-RPC lines from
[Chapter 10, section 6](10_building_linking_testing.md).

---

## 6. Where to go next

You now understand every MCP server surface and have built one end to end. Good
next steps:

- **Extend the notes server.** Add an `edit_note` tool, then call
  `server.notifyResourceUpdated("note://<id>")` (Chapter 06) so subscribers see
  edits live.
- **Add real auth.** Swap the in-memory store for per-principal notes and filter
  by `principal_key` (Chapter 08).
- **Study the reference server.** `examples/bash_shell/server` is a
  larger, real example that exposes shell sessions as tools and files as
  resources.
- **Review optional helpers.** Chapter 13 explains when to use the helper layer
  and when an application-owned JSON parser or a direct object string is clearer.
- **Define an application extension.** Chapter 14 shows how to add a custom
  JSON-RPC method and advertise matching experimental capability settings.
- **Review cache behavior.** Chapter 15 explains automatic list pagination,
  cache scopes, TTL hints, and invalidation responsibilities.
- **Read the spec.** The protocol this library targets lives under the MCP
  specification draft `2026-07-28`; the concepts you learned here map directly to
  its `server/` and `basic/` sections.

Congratulations — you can build MCP servers with `libCppMcp`.
