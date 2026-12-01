# Start Here: The `libCppMcp` Server Guide

Welcome! This guide teaches you how to build an **MCP server** in C++ using
`libCppMcp`, starting from zero. It assumes you are new to coding *and* new to
MCP. We go slowly, explain every new word, and build **one real example server**
(a "notes" server) that grows a little in each chapter.

By the end you will have a working server that can store notes, expose them as
readable data, generate prompts, report progress, ask the client to run a model,
and protect itself with authentication and rate limits.

---

## How this guide is organized

Read the chapters in order the first time. Each one builds on the previous one,
and each adds a new piece to the same example server.

```mermaid
flowchart TD
    A["01 · MCP Concepts Primer<br/>(no code — the big picture)"] --> B["02 · Getting Started<br/>(build & run a tiny server)"]
    B --> C["03 · Tools & Tasks<br/>(actions the model can call)"]
    C --> D["04 · Resources & Templates<br/>(readable data by URI)"]
    D --> E["05 · Prompts & Completion<br/>(reusable message templates)"]
    E --> F["06 · Notifications & Progress<br/>(live updates)"]
    F --> G["07 · MRTR<br/>(ask the client for input)"]
    G --> H["08 · Authentication<br/>(who is calling?)"]
    H --> I["09 · Rate Limiting<br/>(don't get flooded)"]
    I --> J["10 · Build, Link & Test"]
    J --> K["11 · The Complete Notes Server<br/>(everything assembled)"]
    K --> L["12 · 3D Math Server<br/>(Tasks + binary Resource)"]
    L --> M["13 · Optional Helpers<br/>(schemas, JSON fields, results)"]
    M --> N["14 · Custom Methods<br/>(extension JSON-RPC + capabilities)"]
    N --> O["15 · Caching & Pagination<br/>(server defaults and invalidation)"]

    style A fill:#e1f5fe,stroke:#0277bd
    style O fill:#e8f5e9,stroke:#2e7d32
```

| # | Chapter | What you learn |
| --- | --- | --- |
| 01 | [MCP Concepts Primer](01_mcp_concepts_primer.md) | What MCP is, client vs server, JSON-RPC, and the six server "surfaces". No code. |
| 02 | [Getting Started](02_getting_started_server.md) | Install, build, and run a minimal server; understand discovery and `_meta`. |
| 03 | [Tools and Tasks](03_tools_and_tasks.md) | Add actions the model can invoke; handle errors; long-running tasks. |
| 04 | [Resources, Providers, and Templates](04_resources_providers_templates.md) | Expose readable data addressed by a URI. |
| 05 | [Prompts and Completion](05_prompts_and_completion.md) | Provide reusable message templates and argument suggestions. |
| 06 | [Notifications, Subscriptions, and Progress](06_notifications_subscriptions_progress.md) | Send live updates and progress reports. |
| 07 | [Multi Round-Trip Requests (MRTR)](07_mrtr.md) | Ask the client to run a model, show a form, or share its roots. |
| 08 | [Authentication and Authorization](08_authentication_authorization.md) | Know who is calling and what they may do. |
| 09 | [Rate Limiting](09_rate_limiting.md) | Protect the server from being overwhelmed. |
| 10 | [Building, Linking, and Testing](10_building_linking_testing.md) | Build the library, link it, run and test your server. |
| 11 | [The Complete Notes Server](11_complete_notes_server.md) | The full example, assembled and annotated. |
| 12 | [A 3D Math Server](12_3d_math_server.md) | Build inline 3D math Tools, a Task-required matrix Tool, and a binary JPEG Resource. |
| 13 | [Optional Server Helpers](13_server_helpers.md) | Build common Tool schemas, use the shared JSON field accessor, decode MRTR replies, and assemble common results. |
| 14 | [Custom Methods and Experimental Capabilities](14_custom_methods_and_experimental_capabilities.md) | Add an extension-defined JSON-RPC method, advertise experimental settings, return errors, and emit extension notifications. |
| 15 | [Caching and Pagination](15_caching_and_pagination.md) | Understand automatic list pagination, cache hints, visibility scopes, and change-notification invalidation. |

Server callbacks use typed standard results plus explicitly named serialized
strings for open data. `_jsonObj` means a complete JSON object; `_jsonval`
means any complete JSON value.

---

## The example we build: a "notes" server

Every chapter adds to the same program. Here is the finished shape so you can see
where we are heading — do not worry about the details yet.

```mermaid
flowchart LR
    Client["MCP Client<br/>(IDE, agent, app)"] <-->|JSON-RPC| Server["notes-server"]

    subgraph Server
        Tools["Tools<br/>add_note, delete_note,<br/>export_notes, ai_summarize"]
        Resources["Resources<br/>note://&lt;id&gt;"]
        Prompts["Prompts<br/>summarize_notes"]
        Store[("NoteStore<br/>in-memory notes")]
    end

    Tools --> Store
    Resources --> Store
    Prompts --> Store
```

The real, compiling source for this server lives in
[`examples/notes/server/`](../../../examples/notes/server/). Every code snippet
in this guide is taken from that folder, and the folder is compiled as part of
the project's tests, so the code you read here always matches working code.

---

## The one rule to remember

MCP (in the version this library targets, **draft 2026-07-28**) is **stateless**.
That means:

> Every request stands on its own. There is no "login" step that sets up a
> session. Each request re-sends the small amount of context the server needs,
> inside a field called `_meta`.

If that sentence does not make sense yet, that is fine — Chapter 01 explains it
from scratch. Keep reading.

---

## If you get stuck

- Re-read [Chapter 01](01_mcp_concepts_primer.md); most confusion comes from a
  missing concept, not a code bug.
- Compare your code against the working example in
  [`examples/notes/server/`](../../../examples/notes/server/).
- Check [Chapter 10](10_building_linking_testing.md) for build and test errors.
