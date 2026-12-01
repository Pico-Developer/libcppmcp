# Chapter 01 — MCP Concepts Primer

This chapter has **no code**. Its only job is to give you the mental model you
need before you write anything. Read it once, slowly. You can come back to it
whenever a later chapter uses a word you are unsure about.

---

## 1. What problem does MCP solve?

Modern AI apps (chat assistants, coding tools, agents) are much more useful when
they can reach *outside* the model — read your files, call an API, run a command,
look something up. But letting a model do those things safely and consistently
is hard. Every app would invent its own way, and every tool provider would have
to support every app.

**MCP, the Model Context Protocol, is a shared language** so that any MCP-aware
app can talk to any MCP-aware tool provider. You write your capabilities once,
against MCP, and many different apps can use them.

```mermaid
flowchart LR
    subgraph Without MCP
        A1[App A] --- T1[Your Tools A]
        A2[App B] --- T2[Your Tools B again]
    end
    subgraph With MCP
        AA[App A] --> M[MCP]
        AB[App B] --> M
        M --> TT[Your Tools once]
    end
```

---

## 2. Client and server: who is who?

MCP has two roles. It is easy to mix them up at first, so let's be precise.

- The **client** (also called the *host*) is the application the user interacts
  with — an IDE, a desktop assistant, an agent runtime. The client is the one
  that talks to the AI model.
- The **server** is the program **you** build with this library. It offers
  capabilities (tools, data, prompts). It does **not** talk to the model
  directly.

```mermaid
sequenceDiagram
    actor User
    participant Client as Client (the app)
    participant Model as AI Model
    participant Server as Your MCP Server

    User->>Client: "Add a note: buy milk"
    Client->>Model: user message + list of available tools
    Model-->>Client: "call add_note(title=buy milk)"
    Client->>Server: tools/call add_note
    Server-->>Client: created note-1
    Client->>Model: tool result
    Model-->>Client: "Done! I added your note."
    Client-->>User: "Done! I added your note."
```

Notice the model never touches your server. The **client** sits in the middle
and decides when to call your server. Your server just answers requests.

> **Key idea:** your server is a responder. It waits for requests and replies.
> It does not drive the conversation.

---

## 3. What is JSON-RPC?

MCP messages are written in **JSON-RPC 2.0**. You do not need to master it — the
library builds and parses these messages for you — but you should recognize the
shape.

A **request** from the client looks like this:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "method": "tools/call",
  "params": { "name": "add_note", "arguments": { "title": "buy milk" } }
}
```

- `method` is *what* the client wants (here, "call a tool").
- `params` is the *details* for that method.
- `id` ties a response back to its request.

A **response** from your server looks like this:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "result": { "content": [ { "type": "text", "text": "Created note-1" } ] }
}
```

The `id` matches, and `result` holds the answer. If something went wrong at the
*protocol* level, the reply carries an `error` instead of a `result`. (We will
see that tool *failures* are reported differently — inside a normal `result`.
More on that in Chapter 03.)

A **notification** is a message with **no `id`** and therefore **no reply**. It
is a one-way "FYI" — for example, "the list of tools changed". Your server can
send these to interested clients.

---

## 4. "Stateless" and the `_meta` field

Older protocols often start with a handshake: the client "logs in" or
"initializes a session", and the server remembers that session for later
requests. MCP 2026-07-28 does **not** work that way. It is **stateless**.

Stateless means: **each request carries everything the server needs to handle
it**, every time. There is no remembered session. The small bundle of
per-request context lives in a field called `_meta` inside `params`.

```mermaid
flowchart TD
    R["Every request's params"] --> M["_meta"]
    M --> V["protocolVersion<br/>(which MCP version)"]
    M --> CI["clientInfo (optional)<br/>(name + version of the app)"]
    M --> CC["clientCapabilities<br/>(what the client can do<br/>this time)"]
```

Why does this matter to you? Because your server must not "save" who the client
is between calls. If a tool needs to know whether the client can, say, run a
model, it checks *this request's* `_meta`, not something stored earlier.

`protocolVersion` and `clientCapabilities` are required on every request.
`clientInfo` is optional, but clients SHOULD include it for diagnostics and
display. Servers must not use that self-reported identity for security
decisions.

The very first call a client makes is usually `server/discover` — that is how it
learns what your server offers (section 5). It carries `_meta` just like every
other request; there is no separate "login" step that could store it.

> **Key idea:** no sessions. Each request is self-describing and carries `_meta`.
> When you need per-request info, read it from the request context the library
> hands you.

---

## 5. Discovery: how a client learns what you offer

Before using your server, the client asks: "What can you do?" That question is
the `server/discover` method. Your server answers with its name, version, and a
list of **capabilities** — which of the surfaces below are present.

```mermaid
sequenceDiagram
    participant Client
    participant Server as Your MCP Server

    Client->>Server: server/discover
    Server-->>Client: name, version, capabilities:<br/>{ tools, resources, prompts, ... }
    Note over Client: Now the client knows what it may call.
    Client->>Server: tools/list
    Server-->>Client: [ add_note, delete_note, ... ]
    Client->>Server: tools/call add_note
    Server-->>Client: created note-1
```

You never write discovery by hand. The library builds the answer automatically.
The `tools` capability appears once you register a tool; the resource, prompt,
completion, and tasks surfaces are advertised by this library so clients can
probe them. The point is you declare capabilities by *registering objects*, not
by hand-writing a capabilities document.

---

## 6. The six server surfaces

Everything your server exposes falls into one of six **surfaces**. This guide
has a chapter for each. Here is the whole map on one page.

```mermaid
mindmap
  root((MCP Server))
    Tools
      "Do an action"
      tools/list
      tools/call
    Resources
      "Read data by URI"
      resources/list
      resources/read
    Prompts
      "Reusable messages"
      prompts/list
      prompts/get
    Completion
      "Suggest argument values"
      completion/complete
    Tasks
      "Long-running work"
      "explicit task ids"
    Subscriptions
      "Live update streams"
      subscriptions/listen
```

Use this table to decide which surface fits what you want to build:

| You want to… | Use a… | Example in the notes server |
| --- | --- | --- |
| Let the model *do* something (change state, run code) | **Tool** | `add_note`, `delete_note` |
| Let the model *read* stable data by name/URI | **Resource** | `note://note-1` |
| Offer a reusable, fill-in-the-blanks message | **Prompt** | `summarize_notes` |
| Suggest values as the user types an argument | **Completion** | style suggestions |
| Run something that outlives one request | **Task** | `export_notes` as a task |
| Push live updates to interested clients | **Subscription/Notification** | "a note changed" |

A common beginner mistake is using a Tool for read-only data. Rule of thumb:
**if it changes something, it is a Tool; if it only reads, it is a Resource.**

---

## 7. Two transports: how bytes travel

Your server and the client need a pipe to send JSON over. MCP defines two
standard ones, and this library supports both:

- **stdio** — the client launches your server as a child program and talks to it
  through standard input/output. Easiest for local tools. This is the default.
- **Streamable HTTP** — your server listens on a port; the client sends HTTP
  requests. Use this when the server runs separately or remotely.

```mermaid
flowchart LR
    subgraph stdio
        C1[Client] -->|writes to stdin| S1[Your server]
        S1 -->|writes to stdout| C1
    end
    subgraph "Streamable HTTP"
        C2[Client] -->|HTTP POST| S2[Your server on :8080]
        S2 -->|HTTP response| C2
    end
```

One warning that trips up everyone with stdio: **stdout is only for MCP
messages.** If you print debug text to stdout, you corrupt the protocol. Send
logs to stderr instead. (The library already does this for you.)

---

## 8. What you will actually write

With all that in mind, here is what building a server *feels* like in this
library:

1. Create an `MCPServer` object and give it a name.
2. Write small C++ classes for your tools, resources, and prompts.
3. Register them with the server.
4. Call `server.start()`.

The library handles JSON-RPC parsing, discovery, `_meta` validation, routing,
errors, and both transports. You focus on *what your capabilities do*.

The first JSON-library-neutral protocol models are available from:

```cpp
#include "common/MCPTypes.h"
```

They include typed identifiers, capabilities, content blocks, icons,
implementation metadata, and completed Tool/Prompt/Resource results. The header
has no JSON-library include. Open extension and metadata fields use
plain `std::string` values produced by any JSON library. A name ending in
`_jsonObj` requires one complete JSON object. A name ending in `_jsonval`
accepts any complete JSON value.

For example, the typed result model can be constructed without a JSON DOM:

```cpp
CppMcp::CallToolResult result;
CppMcp::ContentBlock text;
text.value =
    CppMcp::TextContent{"Calculation complete", std::nullopt, std::nullopt};
result.content.push_back(text);
result.structuredContent_jsonval =
    R"({"result":42})";
```

You do not call a separate public JSON validator. The library validates the
serialized string when an API consumes it.

Construction-time identity, capabilities, icons, `_meta`, and Tool schemas use
these neutral types. Tool, Prompt, and Resource callbacks also use neutral
arguments, typed context, and typed results. Completion providers, Resource
Templates, and custom method handlers are neutral too. Client events and
requests, authentication/MRTR internals, and custom transport callbacks use
typed values or serialized JSON. Every installed header is JSON-library-neutral;
the internal JSON implementation is private and downstream applications may
choose their own parser without compatibility aliases.

You are ready for [Chapter 02 — Getting Started](02_getting_started_server.md),
where we build and run the smallest possible server.
