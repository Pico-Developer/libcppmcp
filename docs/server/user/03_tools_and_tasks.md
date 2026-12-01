# Chapter 03 — Tools and Tasks

A **Tool** is an action the model can invoke: create something, delete something,
call an API, run a command. This is where most of your server's logic will live.
In this chapter we add two tools to the notes server — `add_note` and
`delete_note` — and then learn how a long job can become a **task**.

---

## 1. How a tool call flows

When the client calls a tool, here is the journey:

```mermaid
sequenceDiagram
    participant Client
    participant Server as MCPServer
    participant Tool as AddNoteTool
    participant Store as NoteStore

    Client->>Server: tools/call add_note {title, body}
    Server->>Server: validate arguments against inputSchema
    Server->>Tool: execute(ctx)
    Tool->>Store: add(title, body)
    Store-->>Tool: "note-1"
    Tool-->>Server: result { id: "note-1" }
    Server-->>Client: tools/call result
```

Two things happen *for free* before your code runs: the server checks the request
is well-formed and validates the arguments against your tool's input schema. Your
`execute()` only runs once the arguments look right.

---

## 2. Anatomy of a Tool

Every tool is a class that inherits from `CppMcpServer::Tool` and does three
things:

1. Declares its identity and input shape in a `Tool::Params`.
2. Passes those params to the base class in its constructor.
3. Implements `execute()`.

```mermaid
classDiagram
    class Tool {
        +execute(ctx, arguments_jsonObj) variant
    }
    class AddNoteTool {
        -store_
        +execute(ctx, arguments_jsonObj) variant
        -makeParams() Params
    }
    Tool <|-- AddNoteTool
```

> **Important:** a tool is configured **once, at construction**, and never
> changed afterward. You fill a `Tool::Params` struct and hand it to the base
> constructor. There are no `setName()`/`setInputSchema()` calls — everything is
> set up front. This keeps a registered tool immutable and predictable.

> **Shared fields:** the fields common to every MCP object — `name`,
> `description`, `title`, `icons`, `_meta`, and an optional `rateLimitRule` —
> come from a base struct, `CppMcpServer::RpcBase::Param`. Each object's
> `Params` inherits it (`struct Params : RpcBase::Param`) and adds its own
> fields (a Tool adds `inputSchema_jsonObj`, `outputSchema_jsonObj`,
> `annotations`, `taskSupport`). So you set `params.name`/`params.title` and the type-specific
> fields the same way, and read them back with the inherited `getName()`,
> `getTitle()`, `getIcons()`, `getMetaJsonObj()`.
>
> `RpcBase` validates immutable display metadata once. `icons` is a
> `std::vector<CppMcp::Icon>`, and `_meta` is an optional `std::string`
> named `meta_jsonObj`. Malformed JSON, invalid icon descriptors, invalid
> metadata keys, and MCP-reserved `_meta` keys cause construction to fail.
> Supply absolute icon URIs such as `https://example.com/icon.png` or
> `data:image/png;base64,...`.

---

## 3. Writing `add_note`

Here is the real tool (full files:
[`include/NoteTools.h`](../../../examples/notes/server/include/NoteTools.h),
[`src/NoteTools.cpp`](../../../examples/notes/server/src/NoteTools.cpp)).

The header declares the class:

```cpp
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
```

Tool configuration and execution do **not** require a particular JSON library.
Schemas and call arguments use ordinary strings named with `_jsonObj`, which
must contain one complete serialized JSON object. Build or parse that text with
any JSON library you prefer, or use the optional helpers under
`server/helper` and `common/helper` for common schemas and primitive fields.
Results use the typed `CppMcp::CallToolResult` model.

The compiled Notes example chooses `jsoncons` as its **application-owned**
serializer for dynamic `structuredContent`. That is an example choice, not a
public `libCppMcp` API requirement.

The implementation has three parts. First, `makeParams()` describes the tool:

```cpp
#include "server/helper/ToolHelper.h"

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

  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({title, body});
  return params;
}
```

The **input schema** is a small piece of [JSON Schema](https://json-schema.org/).
It says: arguments are an object with a string `title` and string `body`, and
`title` is required. Because we listed `title` as required, the server will
reject a call that omits it — you never have to check for that yourself.

The Tool constructor parses and validates this serialized object exactly once.
Malformed JSON, a non-object root, a non-object Tool argument schema, an
unsupported JSON Schema dialect, or an invalid optional `outputSchema` throws
`std::invalid_argument`. Handlers retain the private parsed form for discovery,
argument validation, output validation, and HTTP routing headers; your
application is not tied to that internal JSON representation.

Second, the constructor passes the params up and stores the shared note store:

```cpp
AddNoteTool::AddNoteTool(std::shared_ptr<NoteStore> store)
    : CppMcpServer::Tool(makeParams())
    , store_(std::move(store)) {}
```

Third, `execute()` does the actual work:

```cpp
#include "common/helper/JsonHelper.h"

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
AddNoteTool::execute(const CppMcp::InputContext &ctx,
                     const std::string &arguments_jsonObj) {
  (void)ctx;
  const std::string title =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "title")
          .value_or(std::string());
  const std::string body =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "body")
          .value_or(std::string());

  const std::string id = store_->add(title, body);

  // Application-owned JSON serialization. Any JSON library may produce this
  // string; libCppMcp receives only the serialized value.
  jsoncons::json structured(jsoncons::json_object_arg);
  structured["id"] = id;
  return CppMcp::CallToolResult::makeText(
      "Created " + id,
      structured.to_string());
}
```

`arguments_jsonObj` is the exact JSON object the client sent after the
library validated it against `inputSchema_jsonObj`. `InputContext` separately carries
the principal, typed request/progress identifiers, MRTR retry values, and the
current client capabilities. `JsonHelper` reparses for each accessor, which is
appropriate for a few common fields. Use one application-owned parser for
large or deeply nested inputs.

---

## 4. What a tool result looks like

MCP Tool results carry human/model-readable `content` and may carry
machine-readable `structuredContent`. The convenience factory builds a common
single-text result:

```cpp
CppMcp::CallToolResult result = CppMcp::CallToolResult::makeText(
    "Created note-1",
    R"({"id":"note-1"})");
```

For richer results, populate `result.content` with typed `ContentBlock` values.
Invalid content, metadata, or serialized structured JSON is rejected as an
internal server error instead of being silently rewritten.

---

## 5. Registering the tool

A tool does nothing until you register it with the server. Every MCP object —
tools, resources, prompts, and completion providers — goes through the same
`registerObject` call. The server inspects the object's runtime type and routes
it to the correct registry for you:

```cpp
server.registerObject(
    std::make_shared<NotesServerExample::AddNoteTool>(store));
```

The moment you register **any** tool, discovery starts advertising the `tools`
capability, and `tools/list` includes your tool. No extra wiring needed.

---

## 6. Errors: two very different kinds

This is the single most important idea in the chapter. There are **two** kinds of
failure, and they are reported differently.

```mermaid
flowchart TD
    Start["Something went wrong in a tool"] --> Q{"Is the request itself broken?<br/>(bad params, unknown tool)"}
    Q -->|Yes| Protocol["Protocol error<br/>JSON-RPC 'error'<br/>-32602 etc.<br/><br/>Usually the library does this for you"]
    Q -->|No| Q2{"Did the tool run, but the<br/>operation failed?<br/>(no such note, API down)"}
    Q2 -->|Yes| Domain["Domain error<br/>normal result with<br/>isError: true<br/><br/>You do this in execute()"]
```

- A **protocol error** means the request was malformed — missing required args,
  an unknown tool name. The library returns a JSON-RPC `error` for these
  automatically.
- A **domain error** means the tool ran fine but the *thing it tried to do*
  failed — deleting a note that does not exist, an upstream API returning 500.
  You report these as a **normal result with `isError: true`** so the model can
  see what happened and react.

`delete_note` shows a domain error in practice:

```cpp
std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
DeleteNoteTool::execute(const CppMcp::InputContext &ctx,
                        const std::string &arguments_jsonObj) {
  (void)ctx;
  const std::string id =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "id")
          .value_or(std::string());

  // Application-owned JSON serialization for structuredContent.
  jsoncons::json structured(jsoncons::json_object_arg);
  structured["id"] = id;

  if (!store_->remove(id)) {
    structured["deleted"] = false;
    return CppMcp::CallToolResult::makeText(
        "No note with id " + id,
        structured.to_string(),
        true);
  }

  structured["deleted"] = true;
  return CppMcp::CallToolResult::makeText(
      "Deleted " + id,
      structured.to_string());
}
```

Notice we did **not** check whether `id` is present — the schema marks it
required, so the library already guarantees it. We only handle the domain
outcome: was there actually a note to delete?

> **Beginner mistake to avoid:** returning a JSON-RPC error for a normal
> failure like "not found". Reserve protocol errors for malformed requests. Use
> `isError: true` for everything the model should be able to see and retry.

---

## 7. Try it

Send an `add_note` call (remember the `_meta` block, required on every
request):

```json
{
  "jsonrpc": "2.0",
  "id": "2",
  "method": "tools/call",
  "params": {
    "name": "add_note",
    "arguments": { "title": "Groceries", "body": "milk, eggs" },
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": { "name": "demo", "version": "1" },
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

The reply:

```json
{
  "jsonrpc": "2.0",
  "id": "2",
  "result": {
    "resultType": "complete",
    "structuredContent": { "id": "note-1" },
    "content": [ { "type": "text", "text": "Created note-1" } ]
  }
}
```

---

## 8. Tasks: work that outlives one request

Most tools finish quickly and return their result right away. But some work is
slow — exporting thousands of notes, calling a slow API, crunching data. For
that, MCP has **tasks**: the tool starts the work, returns a **task id**
immediately, and the client polls for the outcome later.

```mermaid
sequenceDiagram
    participant Client
    participant Server
    Note over Client,Server: Normal (synchronous) tool
    Client->>Server: tools/call export_notes
    Server-->>Client: result (right away)

    Note over Client,Server: Same tool, run as a task
    Client->>Server: tools/call export_notes (client supports tasks)
    Server-->>Client: task id + "working"
    Client->>Server: tasks/get {task id}
    Server-->>Client: still working...
    Client->>Server: tasks/get {task id}
    Server-->>Client: completed + final result
```

You opt a tool into tasks with **one line** in its params:

```cpp
params.taskSupport = CppMcp::TaskSupport::Optional;
```

`Optional` means: run as a task **only when the client says it supports tasks**;
otherwise run normally and return the result inline. (`Required` would insist on
tasks.) The server decides which mode to use based on the request's `_meta` — you
do not manage that yourself. Our `export_notes` tool
([`NoteAdvancedTools.cpp`](../../../examples/notes/server/src/NoteAdvancedTools.cpp))
sets exactly this. In ordinary request mode it can also report progress, which
we revisit in [Chapter 06](06_notifications_subscriptions_progress.md). Task
mode is different: Task work does not emit progress or logging notifications.
The client observes it through `tasks/get` or `notifications/tasks`.

Whether a client can use tasks is declared per request in its
`clientCapabilities`. Because MCP is stateless, the server checks that on each
call rather than remembering it.

---

## 9. Where we are

The server can now create and delete notes, and you understand the crucial
distinction between protocol errors and domain errors. Next, in
[Chapter 04 — Resources, Providers, and Templates](04_resources_providers_templates.md),
we let the model *read* those notes back by exposing them as resources.
