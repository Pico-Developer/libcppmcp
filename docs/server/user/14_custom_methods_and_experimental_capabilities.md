# Chapter 14 — Custom Methods and Experimental Capabilities

Tools, Resources, Prompts, Completion, Tasks, and subscriptions should use
their normal MCP APIs. Sometimes an application owns a protocol extension that
does not fit one of those surfaces. `MethodHandler` is the public boundary for
that case.

In this chapter you will:

- add an extension request named `com.example/status`;
- receive typed request metadata and serialized method params;
- return a serialized result object or `JsonRpcError`;
- advertise optional settings under `capabilities.experimental`;
- send an extension notification on the request's response stream.

Use this boundary deliberately. A custom method requires both client and server
applications to understand the same extension contract.

---

## 1. When to use a custom method

Start by choosing the standard surface when one fits:

| Requirement | Prefer |
| --- | --- |
| Ask the server to perform an action | Tool |
| Read addressable data | Resource |
| Generate reusable model messages | Prompt |
| Suggest Prompt or Resource Template arguments | Completion |
| Run work beyond one request | Task-capable Tool |
| Add a protocol operation with its own request/result contract | `MethodHandler` |

A Tool is usually better for model-visible application behavior because clients
already know how to discover, describe, approve, and call Tools. A custom
method is appropriate when you are defining an extension between cooperating
client and server implementations.

```mermaid
flowchart TD
    Need["New server behavior"] --> Standard{"Fits a standard MCP surface?"}
    Standard -->|yes| Surface["Use Tool / Resource / Prompt / Completion"]
    Standard -->|no| Contract{"Both peers implement a documented extension?"}
    Contract -->|no| Redesign["Redesign or keep behavior application-local"]
    Contract -->|yes| Handler["Derive MethodHandler"]
```

---

## 2. The public handler contract

Include:

```cpp
#include "server/Handler/MethodHandler.h"
```

The important methods are:

```cpp
explicit MethodHandler(std::vector<std::string> method_names);

virtual Result handle(
    const CppMcpServer::RequestContext &context,
    const std::string &params_jsonObj) = 0;
```

`Result` is:

```cpp
using Result = std::variant<std::string, CppMcp::JsonRpcError>;
```

Therefore:

- success is one serialized JSON **object** representing the method result;
- failure is an explicit JSON-RPC error;
- `params_jsonObj` is always an object string;
- the library has already removed protocol `_meta` from
  `params_jsonObj`;
- request metadata is available through typed `RequestContext`.

Do not return a complete JSON-RPC envelope. The library adds `jsonrpc`, the
request `id`, `result`, `resultType`, and server metadata.

---

## 3. Keep the public header declarative

Create one header for the class:

```cpp
// StatusMethodHandler.h
#pragma once

#include "server/Handler/MethodHandler.h"

class StatusMethodHandler final : public CppMcpServer::MethodHandler {
 public:
  StatusMethodHandler();
  Result handle(const CppMcpServer::RequestContext &context,
                const std::string &params_jsonObj) override;
};
```

This project keeps definitions out of headers. Put the constructor and request
logic in `StatusMethodHandler.cpp`.

---

## 4. Implement a small request

The method accepts an optional string `detail` and returns a small status
object. `JsonHelper` is enough because the params are simple:

```cpp
// StatusMethodHandler.cpp
#include "StatusMethodHandler.h"

#include "common/helper/JsonHelper.h"

StatusMethodHandler::StatusMethodHandler()
    : MethodHandler({"com.example/status"}) {}

CppMcpServer::MethodHandler::Result StatusMethodHandler::handle(
    const CppMcpServer::RequestContext &context,
    const std::string &params_jsonObj) {
  (void)context;

  const std::optional<std::string> detail =
      CppMcp::JsonHelper::stringMember(params_jsonObj, "detail");

  if (CppMcp::JsonHelper::hasMember(params_jsonObj, "detail") &&
      !detail.has_value()) {
    return CppMcp::JsonRpcError{
        -32602,
        "detail must be a string",
        std::nullopt,
    };
  }

  const std::string selected =
      detail.value_or(std::string("summary"));
  if (selected == "summary") {
    return R"({"status":"ready"})";
  }
  if (selected == "full") {
    return R"({"status":"ready","checks":["transport","registry"]})";
  }

  return CppMcp::JsonRpcError{
      -32602,
      "detail must be summary or full",
      R"({"allowed":["summary","full"]})",
  };
}
```

This first method does not need request metadata, so it explicitly marks
`context` unused. A production implementation should instead use `context` for
trusted per-request data when needed.

For complex or dynamic JSON, parse `params_jsonObj` once with your
application's chosen JSON library and serialize the result object once. Do not
chain many one-field helper calls over a large object.

---

## 5. Use `RequestContext`, not wire `_meta`

`RequestContext` contains validated data for this one request:

| Field or method | Purpose |
| --- | --- |
| `method` | The method name that selected this handler. |
| `requestId` | Typed JSON-RPC id for a request; absent for a notification. |
| `streamKey` | Internal string key for the active response/subscription stream. |
| `protocolVersion` | Validated per-request MCP version. |
| `clientInfo` | Optional typed client identity metadata. |
| `clientCapabilities` | Typed capabilities declared on this request. |
| `principal` | Authenticated server-side principal. |
| `grantedScopes` / `hasScope()` | Trusted scopes established by authentication. |
| `additionalMeta_jsonval` | Valid extension metadata not represented by a typed field. |
| `clientSupportsTasks()` | Convenience capability view. |

Never ask the client to put a trusted principal or scope in normal method
params. Authentication establishes those values before your handler runs.

An authorization check can return an application error:

```cpp
if (!context.hasScope("status.read")) {
  return CppMcp::JsonRpcError{
      -32001,
      "The caller is not allowed to read status",
      std::nullopt,
  };
}
```

Prefer the server-wide authorization callback for policies shared by many
methods. A handler-level check is still useful for extension-specific domain
rules.

---

## 6. Register the handler

Keep a shared pointer for the lifetime of your server setup:

```cpp
std::shared_ptr<StatusMethodHandler> status_handler =
    std::make_shared<StatusMethodHandler>();

if (!server.registerMethodHandler(status_handler)) {
  throw std::runtime_error("Could not register com.example/status");
}
```

Registration fails when:

- the pointer is null;
- every declared method name is empty;
- a declared name conflicts with a built-in MCP method;
- the handler is already bound to another server.

One handler may declare several related method names. Its `handle()` method can
route on `context.method`. Prefer separate classes when methods have unrelated
state or validation; do not create one giant extension dispatcher.

There is no public unregister API for `MethodHandler`. Treat extension method
registration as server setup. The server releases bindings during teardown.
Registering another handler for the same extension name replaces the previous
handler for that name; avoid runtime replacement unless your application owns
the synchronization and behavior change.

---

## 7. Call the extension from a client

The client uses generic `call()`:

```cpp
CppMcpClient::RequestHandle request =
    client.call("com.example/status", R"({"detail":"full"})");
```

The client still:

- injects per-request `_meta`;
- correlates the logical request;
- applies timeout and cancellation;
- emits `RequestCompleted` or `RequestFailed`.

The successful wire response resembles:

```json
{
  "jsonrpc": "2.0",
  "id": 9,
  "result": {
    "resultType": "complete",
    "status": "ready",
    "checks": ["transport", "registry"],
    "_meta": {
      "io.modelcontextprotocol/serverInfo": {
        "name": "example-server",
        "version": "1.0.0"
      }
    }
  }
}
```

The handler returned only `status` and `checks`; the server finalized the
remaining standard fields.

---

## 8. Advertise an experimental capability

A custom method is not automatically advertised by discovery. When clients
need to discover the extension, register an experimental capability before
starting the server:

```cpp
if (!server.registerExperimentalCapability(
        "com.example/status",
        R"({"methods":["com.example/status"],"version":1})")) {
  throw std::runtime_error("Could not register status capability");
}
```

Discovery then contains:

```json
{
  "capabilities": {
    "experimental": {
      "com.example/status": {
        "methods": ["com.example/status"],
        "version": 1
      }
    }
  }
}
```

The key must be non-empty and the value must be one serialized JSON object.
Calling `registerExperimentalCapability()` again with the same key replaces
its settings. You can inspect or remove entries with:

```cpp
const std::map<std::string, std::string> capabilities =
    server.experimentalCapabilitiesJsonObj();

server.unregisterExperimentalCapability("com.example/status");
```

`experimental` is a server capability map. It is different from standardized
or separately specified entries under `capabilities.extensions`. Use the
standard capability location when an MCP extension defines one.

Advertisement and implementation are separate:

- registering only the capability tells clients about behavior that is not
  available;
- registering only the method leaves clients no standard discovery clue;
- keep both under one startup path and test them together.

---

## 9. Emit an extension notification

During an active request, a handler can send a notification on that request's
response stream:

```cpp
const bool sent = sendNotification(
    context.streamKey,
    "notifications/com.example/status",
    R"({"phase":"checking"})");
if (!sent) {
  // The stream may already be closed; continue without assuming delivery.
}
```

The params argument must be one serialized object. The client receives an
unrecognized but structurally valid method as `ClientEventType::GenericNotification`
with:

- `event.method == "notifications/com.example/status"`;
- `event.data_jsonval` containing the notification params.

This is stream-scoped delivery:

- `context.streamKey` identifies the current open request stream;
- a principal, method name, or Resource URI is not a stream key;
- delivery can fail when the stream has already closed;
- a notification is not a durable event queue.

For Streamable HTTP in this implementation, the request must have an SSE
response stream. A custom request gets one when it includes
`_meta.progressToken`; the built-in client can preserve a token supplied through
generic `call()`:

```cpp
client.call(
    "com.example/status",
    R"({"detail":"full","_meta":{"progressToken":"status-1"}})");
```

Without a progress token, an ordinary custom HTTP request uses a single JSON
response and there is no active sink for an inline notification. Stdio does not
have that HTTP response-mode distinction, but extension clients should still
document whether notifications are expected and how they are correlated.

For out-of-band notifications after the original request completes, use a
documented `subscriptions/listen` filter and subscription stream rather than
retaining a request's `streamKey`.

---

## 10. Progress, cancellation, and stream cleanup

`MethodHandler` also exposes:

```cpp
bool sendProgressNotification(...);
virtual bool onNotificationCancelCall(
    const CppMcp::RequestId &request_id);
virtual void onStreamClosed(const std::string &stream_key);
```

Use progress only when the request supplied a progress token. Store enough
thread-safe in-flight state to map cancellation and stream closure to the work
you started.

```mermaid
sequenceDiagram
    participant Client
    participant Server
    participant Handler

    Client->>Server: com.example/export + progressToken
    Server->>Handler: handle(context, params)
    Handler--)Client: notifications/progress
    alt client cancels
      Client->>Server: notifications/cancelled
      Server->>Handler: onNotificationCancelCall(requestId)
    else response stream closes
      Server->>Handler: onStreamClosed(streamKey)
    end
```

Callbacks may arrive from server transport threads. Synchronize handler-owned
state, do not hold a mutex while sending notifications, and make cleanup
idempotent.

---

## 11. Error and exception rules

Return `JsonRpcError` for expected request or domain failures:

```cpp
return CppMcp::JsonRpcError{
    -32602,
    "query must be a string",
    R"({"field":"query"})",
};
```

Rules:

- `message` should be concise and safe to show to a caller;
- `data_jsonval`, when present, must be valid serialized JSON of any root type;
- use `-32602` for malformed method params;
- define and document extension-specific server error codes when needed.

The success string must parse as an object. A scalar, array, malformed string,
a non-string `resultType`, or invalid result `_meta` becomes an internal error.
The library accepts extension-defined string `resultType` values and preserves
them; when the field is absent it adds `"complete"`.

Uncaught exceptions are contained and returned as a generic internal error.
The exception text is not sent to the client. Log safe diagnostics yourself,
but do not throw secrets and expect them to remain useful to the caller.

For notifications sent *to* a `MethodHandler`, JSON-RPC has no response. The
server calls `handle()` and discards its returned value; exceptions are
contained. Define notification behavior separately from request behavior if
your handler accepts both.

---

## 12. Testing checklist

Add tests for the entire contract:

1. discovery advertises the expected experimental settings;
2. a valid request returns the expected result object;
3. missing, malformed, and wrong-type params return `-32602`;
4. built-in method names cannot be overridden;
5. invalid serialized success/error data is converted to a safe internal
   error;
6. authenticated principal and scopes come from `RequestContext`, not params;
7. extension notifications arrive as `GenericNotification`;
8. cancellation and stream closure clean up long-running work;
9. stdio and HTTP produce equivalent JSON-RPC results;
10. exceptions do not leak sensitive text.

The repository fixture demonstrates a compiled multi-method extension in:

```text
tests/cpp/server_fixture/src/TestMethodHandler.cpp
```

Use that file for transport-level test patterns, not as an application API to
include.

---

## Checkpoint

You should now be able to:

1. decide when a custom method is justified;
2. derive a declaration-only `MethodHandler`;
3. validate params and return a serialized object or `JsonRpcError`;
4. register the handler and check registration failure;
5. advertise matching experimental capability settings;
6. consume trusted per-request metadata through `RequestContext`;
7. send and test a stream-scoped extension notification.

Return to the [Server Guide index](00_start_here.md), or continue with the
[Server Internals Guide](../contributor/00_start_here_for_contributors.md) when
you want to modify extension dispatch inside the library.

Next: [Chapter 15 — Caching and Pagination](15_caching_and_pagination.md).
