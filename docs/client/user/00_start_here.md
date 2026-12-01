# Start Here: The `libCppMcp` Client Guide

Welcome! This guide teaches you how to build an **MCP client** in C++ with
`libCppMcp`. It assumes you are new to MCP, callbacks, asynchronous programming,
and possibly C++ itself.

We build one small **console client** throughout the guide. It starts by
connecting to a server and printing discovery information. Later chapters add
Tools, Resources, Prompts, notifications, Multi Round-Trip Requests, Tasks,
cancellation, restart, and custom transports.

---

## How to read this guide

Read the chapters in order the first time. Each chapter assumes you understand
the previous one.

```mermaid
flowchart TD
    A["01 · Client Concepts<br/>Who calls whom?"] --> B["02 · First Connection<br/>Create, start, discover"]
    B --> C["03 · Events & Correlation<br/>Understand callbacks and handles"]
    C --> HLP["04 · Event Helpers<br/>Optional typed extraction"]
    HLP --> D["05 · Server Features<br/>Tools, Resources, Prompts"]
    D --> E["06 · Notifications<br/>Progress and subscriptions"]
    E --> F["07 · MRTR<br/>Sampling, elicitation, roots, custom requests"]
    F --> G["08 · Tasks<br/>Poll, update, cancel"]
    G --> H["09 · Lifecycle & Transports<br/>Stop, restart, HTTP, stdio, custom"]
    H --> I["10 · Errors & Threading<br/>Timeouts, cancellation, safe state"]
    I --> J["11 · Build & Test<br/>CMake and verification"]
    J --> K["12 · Complete Client<br/>Everything together"]
    K --> L["13 · 3D Math Client<br/>Tasks + binary Resource"]
    L --> M["14 · Caching & Pagination<br/>Fresh data without waste"]

    style A fill:#e1f5fe,stroke:#0277bd
    style M fill:#e8f5e9,stroke:#2e7d32
```

| # | Chapter | What you learn |
| --- | --- | --- |
| 01 | [MCP Client Concepts](01_mcp_client_concepts.md) | Client/server roles, JSON-RPC, stateless metadata, and asynchronous events. |
| 02 | [Your First Client](02_first_client.md) | Configure a transport, start the client, discover a server, and stop cleanly. |
| 03 | [Events and Correlation](03_events_and_correlation.md) | Read `ClientEvent`, use `RequestHandle`, and safely attach `userData`. |
| 04 | [Optional Event Data Helpers](04_event_data_helpers.md) | Extract common typed values without repetitive JSON parsing. |
| 05 | [Calling Server Features](05_calling_server_features.md) | List and call Tools, read Resources, get Prompts, and request Completion. |
| 06 | [Notifications and Subscriptions](06_notifications_and_subscriptions.md) | Receive progress, logs, list changes, resource updates, and subscription acknowledgements. |
| 07 | [Multi Round-Trip Requests](07_mrtr_and_custom_requests.md) | Fulfill sampling, elicitation, roots, and extension-defined `CustomRequest` events. |
| 08 | [Tasks](08_tasks.md) | Understand task handles, polling, task input, updates, and cancellation. |
| 09 | [Lifecycle and Transports](09_lifecycle_and_transports.md) | Stop/restart safely and choose HTTP, stdio, or a custom transport. |
| 10 | [Errors, Timeouts, and Threading](10_errors_timeouts_threading.md) | Handle failures, cancellation, callback concurrency, and application state. |
| 11 | [Building and Testing](11_building_testing.md) | Link the library, run the fixture server, and test both transports. |
| 12 | [The Complete Console Client](12_complete_console_client.md) | Assemble the full example and trace its runtime behavior. |
| 13 | [A Client for the 3D Math Server](13_3d_math_client.md) | Coordinate inline Tools, Task polling, and a binary Resource. |
| 14 | [Caching and Pagination](14_caching_and_pagination.md) | Cache complete results safely, invalidate them on notifications, and traverse opaque cursor pages. |

---

## What the finished client does

```mermaid
flowchart LR
    User["Console user"] --> App["Your console client"]
    App -->|"non-blocking requests"| MCP["MCPClient"]
    MCP <-->|"JSON-RPC over HTTP or stdio"| Server["MCP server"]
    MCP -->|"ClientEvent callbacks"| App

    subgraph "Features learned"
      Discover
      Tools
      Resources
      Prompts
      Notifications
      MRTR
      Tasks
    end

    App --> Discover
    App --> Tools
    App --> Resources
    App --> Prompts
    App --> Notifications
    App --> MRTR
    App --> Tasks
```

The important architectural rule is:

> **Public client calls never wait for a server response.**

A call such as `client.listTools()` returns a small numeric
`RequestHandle` immediately. The result arrives later through the one callback
you put in `ClientCreateInfo`.

This design keeps your UI, game loop, agent scheduler, or server process
responsive while network and model work happen in the background.

---

## Raw JSON or optional helpers

Every event exposes the complete protocol payload through
`event.data_jsonval`. Advanced applications and protocol inspectors can
parse that string with any JSON library.

For common operations, the optional headers under `client/helper` remove
repetitive type and member checks:

```cpp
#include "client/helper/ToolsEventHelper.h"

void handleTools(const CppMcpClient::ClientEvent &event) {
  for (const std::string &name :
       CppMcpClient::ToolsEventHelper::names(event)) {
    std::cout << name << '\n';
  }
}
```

For a few fields inside application-defined object JSON, both clients and
servers can also include:

```cpp
#include "common/helper/JsonHelper.h"

const std::optional<std::string> status =
    CppMcp::JsonHelper::stringMember(object_jsonObj, "status");
```

Helpers are stateless and never modify the event. They return owned typed
models, strings, vectors, and optionals. When an event does not match or a
standard payload is malformed, they return an empty value instead of exposing
a partially parsed result.

Use whichever style fits your application:

```mermaid
flowchart LR
    EVENT["ClientEvent"] --> RAW["event.data_jsonval<br/>complete JSON text"]
    EVENT --> HELPER["client/helper namespaces<br/>owned typed values"]
    RAW --> JSONHELPER["common/helper/JsonHelper<br/>small known objects"]
    RAW --> APP["Application"]
    HELPER --> APP
    JSONHELPER --> APP
```

Chapter 04, [Optional Event Data Helpers](04_event_data_helpers.md), documents
all helper namespaces, ownership, strict malformed-data handling, and examples
for discovery, Tools, Resources, Prompts, Completion, notifications, MRTR, and
Tasks.

Chapter 13 then compares two compiled choices: the console client needs no JSON
library, while the Math3D client uses POCO JSON for dynamic open payloads.

---

## Before Chapter 01

You do not need to memorize JSON-RPC or the MCP specification. You should be
comfortable with:

- reading a small C++ function;
- creating a struct and setting fields;
- compiling a CMake project;
- understanding that a callback is a function called later.

If any of those are unfamiliar, continue anyway. The chapters introduce them
slowly and repeat the important patterns.

Start with [Chapter 01 — MCP Client Concepts](01_mcp_client_concepts.md).
