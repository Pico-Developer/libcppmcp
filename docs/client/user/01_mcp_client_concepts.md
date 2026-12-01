# Chapter 01 — MCP Client Concepts

This chapter has almost no code. Its purpose is to explain what an MCP client
does and how `libCppMcp` represents asynchronous work.

If you have only built servers before, pay special attention to the direction
of each message.

---

## 1. Client and server are different jobs

An MCP **server** offers capabilities:

- Tools that perform actions;
- Resources that expose readable data;
- Prompts that produce reusable messages;
- Completion providers that suggest argument values.

An MCP **client** uses those capabilities on behalf of an application. The
client is commonly part of an IDE, agent runtime, desktop assistant, or command
line program.

```mermaid
flowchart LR
    User --> App["Your application"]
    App --> Client["MCP client"]
    Client <-->|"MCP JSON-RPC"| Server["MCP server"]
    App <--> Model["AI model"]
```

The client is responsible for deciding when to ask the server for information
or action. The server does not control the client's application loop.

---

## 2. Requests, responses, and notifications

There are three message shapes you need to recognize.

### Request

A request asks for work and has an `id`:

```json
{
  "jsonrpc": "2.0",
  "id": "42",
  "method": "tools/list",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

### Response

The response repeats that `id` and contains either `result` or `error`:

```json
{
  "jsonrpc": "2.0",
  "id": "42",
  "result": {
    "resultType": "complete",
    "tools": [],
    "ttlMs": 0,
    "cacheScope": "public"
  }
}
```

### Notification

A notification has a method but no request `id`, because no response is
expected:

```json
{
  "jsonrpc": "2.0",
  "method": "notifications/tools/list_changed"
}
```

`MCPClient` builds and parses these shapes for you. You normally work with
methods such as `listTools()` and events such as `ToolsListChanged`.

---

## 3. MCP 2026-07-28 is stateless

Every request carries the protocol version and client capabilities needed for
that request. The server does not remember an initialization session.

```mermaid
flowchart TD
    Call["client.listTools()"] --> Params["tools/list params"]
    Params --> Meta["required _meta"]
    Meta --> Version["protocolVersion"]
    Meta --> Capabilities["clientCapabilities"]
    Meta --> Info["optional clientInfo"]
```

`libCppMcp` injects this `_meta` object from `ClientCreateInfo` on every request.
You do not manually rebuild it for `listTools()`, `readResource()`, or the other
convenience methods.

This also means capabilities are **per request**. If your client can fulfill
sampling or elicitation, declare that support in `ClientCreateInfo` before
constructing `MCPClient`.

Capability settings are objects, not booleans. Extension IDs are prefixed names:

```cpp
info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
    std::string("{}");
```

The constructor converts these neutral models into private wire JSON once and
rejects malformed serialized settings so the client does not send invalid
request metadata.

### Protocol version selection in this library

The MCP specification permits a client to retry with a mutually supported
version after discovery or an `UnsupportedProtocolVersion` error. The current
`MCPClient` deliberately implements only MCP `2026-07-28`:

```cpp
info.protocolVersion = CppMcp::kDefaultMcpProtocolVersion;
```

The value is immutable for the life of that `MCPClient`. Construction rejects
any non-empty version that this build does not support, and the client does not
automatically rebuild or retry a request with a version reported by the server.
Inspect `DiscoveryResult::supportedVersions` for diagnostics, but construct a
different client implementation if you need another protocol version or
legacy `initialize` compatibility.

---

## 4. Why the client is event-driven

Network requests, model calls, user forms, and long-running tasks can take an
unknown amount of time. Blocking the application thread until each operation
finishes would make a UI freeze and would prevent an agent from doing other
work.

`MCPClient` therefore uses this pattern:

```mermaid
sequenceDiagram
    participant App as Application thread
    participant Client as MCPClient
    participant Server as MCP server
    participant Event as Event worker

    App->>Client: listTools()
    Client-->>App: RequestHandle immediately
    Client->>Server: tools/list
    Server-->>Client: tools/list result
    Client->>Event: queue ClientEvent
    Event-->>App: eventCallback(RequestCompleted)
```

The original call and the later callback are correlated with a
`RequestHandle`.

---

## 5. The four kinds of events

You can organize `ClientEventType` into four groups.

| Group | Examples | Meaning |
| --- | --- | --- |
| Lifecycle | `Started`, `Stopped`, `TransportError` | The client run or transport changed state. |
| Terminal request | `RequestCompleted`, `RequestFailed`, `RequestTimedOut`, `RequestCancelled`, `Discovery` | One logical request is finished. |
| Notification | `Progress`, `ToolsListChanged`, `ResourceUpdated`, `GenericNotification` | The server sent an asynchronous update. |
| MRTR input | `SamplingRequest`, `ElicitationRequest`, `RootsRequest`, `CustomRequest` | The server needs client-owned input before it can finish the original request. |

A request accepted by `MCPClient` receives exactly one terminal event.
Notifications and MRTR input events can arrive before that terminal event.

---

## 6. Logical handles versus JSON-RPC ids

The `RequestHandle` you receive is an application-facing identifier:

```cpp
CppMcpClient::RequestHandle handle = client.listTools();
```

It is not the JSON-RPC wire `id`.

This distinction matters for Multi Round-Trip Requests. One logical request can
use several JSON-RPC ids as the client retries the operation, but the
application sees the same `RequestHandle` for the entire workflow.

```mermaid
flowchart LR
    Handle["RequestHandle 7"] --> First["JSON-RPC id 101<br/>input_required"]
    Handle --> Retry["JSON-RPC id 102<br/>complete"]
```

Handles remain unique across stop/start cycles, so a stale handle cannot refer
to work from a later run.

---

## 7. What the library owns

`MCPClient` owns:

- built-in transport state;
- request and subscription workers;
- event callback workers;
- request correlation maps;
- timeout tracking;
- MRTR retry state.

Your application owns:

- the `MCPClient` object;
- all data referenced by `ClientEvent::userData`;
- synchronization for state shared by callbacks;
- decisions about how to fulfill MRTR input;
- when to start and stop the client.

The library never deletes or dereferences `userData`.

---

## 8. Neutral protocol models

`common/MCPTypes.h` contains the first JSON-library-neutral public models:

- `RequestId` and `ProgressToken`;
- `ClientCapabilities` and `ServerCapabilities`;
- standard text, image, audio, Resource-link, and embedded-Resource content;
- completed Tool, Prompt, and Resource results;
- icons, annotations, and implementation metadata.

The header uses only the C++ standard library. Fields whose MCP type is open or
extension-defined use plain `std::string`. The suffix documents the root type:

- `_jsonObj` requires one complete JSON object;
- `_jsonval` accepts any complete JSON value.

```cpp
#include "common/MCPTypes.h"

CppMcp::CallToolResult result;
result.structuredContent_jsonval =
    R"({"answer":42,"source":"cache"})";
```

You may create that string with any JSON library:

```cpp
nlohmann::json value = {
    {"answer", 42},
    {"source", "cache"},
};
result.structuredContent_jsonval = value.dump();
```

Do not use an empty string for JSON null. Use the literal serialized value
`"null"`. Use `"{}"` for an empty object.

There is no separate public `validateJson()` API. The library parses and
validates these strings when a later API consumes them, so malformed
JSON or an incorrect object root fails at that boundary rather than requiring a
manual pre-validation call.

Normal `MCPClient` request methods accept typed values or object strings.
`ClientEvent::data_jsonval` contains the raw event payload, and standard event
helpers return owned typed models. Canonical MRTR and custom transports use
typed values or serialized JSON without exposing a DOM library. Every installed header is
JSON-library-neutral; the library's `jsoncons` parsing and validation utilities
are private implementation details.

---

## Checkpoint

Before continuing, make sure these statements make sense:

1. A client calls server capabilities; a server offers them.
2. Public request methods return immediately.
3. Results arrive through one callback.
4. `RequestHandle` correlates a whole logical operation.
5. Every request carries its own protocol metadata.

Next: [Chapter 02 — Your First Client](02_first_client.md).
