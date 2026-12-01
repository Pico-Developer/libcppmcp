# Chapter 05 — Prompts and Completion

A **Prompt** is a reusable, fill-in-the-blanks message template that a user can
pick from a menu. Where a Tool *acts* and a Resource *reads*, a Prompt *produces
ready-to-send messages* for the model. **Completion** is the helper that suggests
values as the user fills in a prompt's arguments.

In this chapter we add a `summarize_notes` prompt and a completion provider for
its `style` option.

---

## 1. Where prompts fit

```mermaid
flowchart LR
    User["User picks a prompt<br/>from a menu"] --> Client
    Client -->|prompts/get summarize_notes| Server
    Server -->|messages ready to send| Client
    Client -->|sends messages| Model
```

A prompt does not talk to the model itself. It hands the client a set of
messages; the client sends them. This keeps the server in its lane: it prepares
material, the client runs the model.

---

## 2. Declaring a prompt and its arguments

Like tools and resources, a prompt is **immutable** — configured once with
`Prompt::Params`. Arguments are declared up front in `params.arguments` (full
files:
[`include/NotePrompts.h`](../../../examples/notes/server/include/NotePrompts.h),
[`src/NotePrompts.cpp`](../../../examples/notes/server/src/NotePrompts.cpp)).

```cpp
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
```

A `Prompt::PromptArgument` has a `name`, a `description`, and a `required` flag.
Declared arguments show up in `prompts/list` so the client knows what to ask the
user for.

---

## 3. Producing the messages

`get()` builds the actual message list. Ours reads every note title from the
store and injects it into a single user message:

```cpp
#include "server/helper/PromptHelper.h"

std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
SummarizeNotesPrompt::get(
    const CppMcp::InputContext &ctx,
    const std::map<std::string, std::string> &arguments) {
  (void)ctx;
  const auto found = arguments.find("style");
  const std::string style =
      found == arguments.end() ? "brief" : found->second;

  std::string text = "Summarize the following notes (" + style + " style):\n";
  for (const Note &note : store_->list())
    text += "- " + note.title + "\n";

  return CppMcpServer::PromptHelper::textResult(
      CppMcp::MessageRole::User,
      std::move(text),
      std::string("Summarize stored notes"));
}
```

Prompt arguments are always strings in MCP, so the callback receives a standard
string map. Typed `MessageRole` and `ContentBlock` values prevent invalid roles
or malformed content from reaching the wire.

Register it exactly like the others:

```cpp
server.registerObject(
    std::make_shared<NotesServerExample::SummarizeNotesPrompt>(store));
```

---

## 4. Completion: suggesting argument values

When a user is filling in the `style` argument, the client can ask your server
for suggestions via `completion/complete`. A **CompletionProvider** answers that.

```mermaid
sequenceDiagram
    participant User
    participant Client
    participant Server as StyleCompletionProvider
    User->>Client: types "b" in the style box
    Client->>Server: completion/complete ref=summarize_notes, style="b"
    Server-->>Client: ["brief", "bullets"]
    Client-->>User: shows suggestions
```

A completion provider is **bound to a reference** — either a prompt name or a
resource-template URI. Ours binds to the `summarize_notes` prompt. The binding is
set once, in the constructor, through the `CompletionProvider::Params`:

```cpp
StyleCompletionProvider::StyleCompletionProvider()
    : CppMcpServer::CompletionProvider(makeParams()) {}

CppMcpServer::CompletionProvider::Params StyleCompletionProvider::makeParams() {
  CppMcpServer::CompletionProvider::Params params;
  params.kind = CppMcp::CompletionRefKind::Prompt;  // Prompt vs Resource
  params.name = "summarize_notes";                  // the reference it serves
  params.description = "Suggested summary styles.";
  return params;
}
```

`CompletionProvider::Params` inherits the shared `RpcBase::Param` (so the
reference value is the `name` field) and adds `kind`. The reference is the
prompt name here; for a resource-template completer it would be the template
URI with `kind = CompletionRefKind::Resource`.

The `complete()` method receives ordinary C++ strings and returns a typed
`CppMcp::CompletionResult`. No JSON library is required for this callback:

```cpp
#include "server/helper/CompletionHelper.h"

CppMcp::CompletionResult StyleCompletionProvider::complete(
    const std::string &principal_key,
    const std::string &argument_name,
    const std::string &argument_value,
    const std::map<std::string, std::string> &context_arguments) {
  (void)principal_key;
  (void)context_arguments;
  if (argument_name == "style") {
    return CppMcpServer::CompletionHelper::prefixMatches(
        {"brief", "detailed", "bullets"}, argument_value);
  }
  return CppMcp::CompletionResult();
}
```

`argument_name` tells you which argument the user is editing;
`argument_value` is what they have typed. The optional helper preserves
candidate order, sets `total`, and sets `hasMore` if the result was truncated.

`context_arguments` contains variables the client already resolved. For
example, a city completion provider could use an already-selected `country`
value:

```cpp
const auto country = context_arguments.find("country");
if (country != context_arguments.end() && country->second == "Japan") {
  result.values = {"Kyoto", "Osaka", "Tokyo"};
}
```

The result fields are:

| Field | Meaning |
|---|---|
| `values` | Candidate strings returned to the client. |
| `total` | Optional total number of available candidates. It cannot be smaller than the number returned. |
| `hasMore` | Optional indication that more candidates exist. |
| `meta_jsonObj` | Optional serialized result `_meta` object string. |

Register it the same way as everything else:

```cpp
server.registerObject(
    std::make_shared<NotesServerExample::StyleCompletionProvider>());
```

The library caps completion results at 100 values automatically and sets
`hasMore` when it truncates a larger list. Invalid totals or malformed result
metadata become deterministic internal errors instead of invalid wire output.
`CompletionHelper::prefixMatches()` applies the same 100-value cap before
returning, including when a caller supplies a larger requested limit.

---

## 5. Try it

Fetch the prompt, choosing the `bullets` style:

```json
{ "jsonrpc": "2.0", "id": "4", "method": "prompts/get",
  "params": { "name": "summarize_notes", "arguments": { "style": "bullets" },
    "_meta": { "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": { "name": "demo", "version": "1" },
      "io.modelcontextprotocol/clientCapabilities": {} } } }
```

The reply's `messages[0].content.text` begins with
`Summarize the following notes (bullets style):` followed by each note title.

---

## 6. Where we are

Your server now offers actions (Tools), readable data (Resources), and reusable
message templates (Prompts) with argument suggestions (Completion). That is the
"static" half of MCP.

The next chapters cover the "live" half. In
[Chapter 06 — Notifications, Subscriptions, and Progress](06_notifications_subscriptions_progress.md)
we make the server push updates: progress bars for slow work and "something
changed" signals.
