# `libCppMcp` Server Internals Tutorial for Contributors

## Beginner orientation — MCP, the spec, and contribution work

MCP, the Model Context Protocol, is a JSON-RPC-based protocol for connecting
clients/hosts to servers that expose Tools, Resources, Prompts, Completion, and
other capabilities. This project implements the MCP draft **2026-07-28**
stateless model: `server/discover` describes the server, every request carries
`_meta`, and runtime state is represented with explicit ids such as request
ids, subscription ids, task ids, resource URIs, and principals.

- **Why this document matters:** contributors need to understand protocol intent
  before changing code paths that affect compatibility, safety, or dispatch.
- **What this document covers:** the library layout, major invariants,
  architecture entry points, contributor rules, and the full contributor reading
  order.
- **How to use it:** read this once before modifying server internals, then jump
  to the focused contributor tutorial for the subsystem you are changing.

This tutorial is for contributors who will modify `libCppMcp` itself. It assumes
you have limited knowledge of MCP, the repository, and the server architecture.
It starts with the basic mental model, then walks through the code layers,
ownership rules, request flow, extension points, and testing workflow.

If you only want to build an MCP server using the public API, start with
[MCP Server Usage Tutorial Reading Guide](../user/00_start_here.md). If you
want to change framework behavior, read this document and
[Server Architecture in `libCppMcp`](01_server_architecture.md).

If your change is primarily in `MCPClient`, client transports, event routing,
or client fixtures, use the separate
[Client Internals Guide](../../client/contributor/00_start_here_for_contributors.md).

Recommended contributor reading order:

1. [Start here for contributors](00_start_here_for_contributors.md)
2. [Server architecture](01_server_architecture.md)
3. [Transport internals](02_transport_internals.md)
4. [Wire protocol, request context, and dispatch](03_wire_protocol_and_dispatch.md)
5. [MCP objects, handlers, registries, and runtime internals](04_mcp_objects_and_registries.md)
6. [Runtime features: progress, subscriptions, tasks, MRTR, and cancellation](05_runtime_features.md)
7. [Security, auth, OAuth, and rate limiting](06_security_auth_rate_limit.md)
8. [Build, testing, debugging, examples, and workflow](07_build_testing_debugging.md)
9. [Expanding the test suite](08_expanding_test_suite.md)
10. [Server helper architecture](09_server_helper_architecture.md)

```mermaid
flowchart TD
    START[00 Start here] --> ARCH[01 Architecture]
    ARCH --> TRANSPORT[02 Transport internals]
    ARCH --> DISPATCH[03 Wire protocol and dispatch]
    DISPATCH --> OBJECTS[04 MCP objects and registries]
    OBJECTS --> RUNTIME[05 Runtime features]
    TRANSPORT --> SECURITY[06 Security and rate limits]
    RUNTIME --> TESTING[07 Build/testing/debugging]
    SECURITY --> TESTING
    TESTING --> EXPAND[08 Expanding tests]
    EXPAND --> HELPERS[09 Server helpers]
```

---

## Chapter 1 — What this project is

`libCppMcp` is a C++17 implementation framework for the MCP draft
**2026-07-28** stateless protocol. It includes:

- a server framework (`libCppMcp/include/server`, `libCppMcp/src/server`);
- a client framework (`libCppMcp/include/client`, `libCppMcp/src/client`);
- shared JSON, protocol, OAuth, and MRTR helpers (`libCppMcp/include/common`,
  `libCppMcp/src/common`);
- a reference bash-shell MCP server (`examples/bash_shell/server`);
- integration fixture servers/clients (`tests/cpp`) and pytest suites
  (`tests/python`).

The server framework has two users:

1. **Embedders**: people who write Tools, Resources, Prompts, and server apps.
2. **Contributors**: people who modify `libCppMcp` internals.

Public headers should stay focused on embedder concepts. Complex implementation
details should stay in `.cpp` files or `private/server` / `private/common`
headers.

---

## Chapter 2 — Protocol assumptions that shape the code

This codebase intentionally follows the MCP 2026-07-28 stateless model:

- `server/discover` replaces initialize-style lifecycle behavior.
- Every request, including `server/discover`, carries protocol version and
  client capabilities in `params._meta`; `clientInfo` is optional.
- There are no MCP protocol sessions.
- JSON-RPC batch arrays are rejected.
- Long-lived state is explicit: request ids, subscription ids, task ids,
  resource URIs, shell ids, and authenticated principals.
- Client-owned input flows use MRTR `input_required`, not server-initiated
  built-in `roots/list`, `sampling/createMessage`, or `elicitation/create`
  requests.
- Streamable HTTP routing headers must match the JSON body.

When adding or changing code, ask:

> Does this feature depend on remembered protocol state from a previous request?

If the answer is yes, redesign it around explicit state carried by the current
request or an application-owned id.

---

## Chapter 3 — Repository map for server contributors

Important server directories:

| Path | Purpose |
| --- | --- |
| `libCppMcp/include/server/` | Public server API for embedders. Keep this stable and concept-focused. |
| `libCppMcp/include/server/Rpc/` | The MCP object family: `RpcBase` and its subclasses (`Tool`, `Resource`, `ResourceProvider`, `ResourceTemplate`, `Prompt`, `CompletionProvider`). |
| `libCppMcp/include/server/Handler/` | Method-dispatch layer public API (`MethodHandler`, `RequestContext`). |
| `libCppMcp/include/server/Transport/` | Transport-tier public API (`Transport`, `MCPOAuth`). |
| `libCppMcp/include/server/helper/` | Optional server helpers for common schemas, MRTR responses, and result construction. |
| `libCppMcp/src/server/` | Server implementation files. Truly cross-cutting pieces (`MCPServer`, `RateLimiter`, `Logger`) live at this root; everything else sits under a `Rpc/`, `Handler/`, or `Transport/` sub-bucket mirroring the headers. |
| `libCppMcp/src/server/helper/` | Implementations of the optional public server helpers. |
| `libCppMcp/src/server/Rpc/` | Implementations of the MCP object family (plus `JsonSchemaValidator`). |
| `libCppMcp/src/server/RequestStateProtection.cpp` | Server-owned HMAC/AES protection for opaque MRTR continuation state. |
| `libCppMcp/src/server/Handler/` | Method handlers and dispatch/task lifecycle (`ToolsHandler`, …, `TaskManager`). |
| `libCppMcp/src/server/Transport/` | Transports, wire protocol, admission policy, and the OAuth/JWT auth cluster. |
| `libCppMcp/private/server/` | Internal helper declarations not installed as public API, bucketed by tier (`Rpc/`, `Handler/`, `Transport/`); implementations live under the matching `libCppMcp/src/server/` path. |
| `libCppMcp/include/common/` | Shared protocol constants, JSON-neutral types, MRTR types, and `common/helper/JsonHelper.h`. |
| `libCppMcp/src/common/` | Implementations of shared helpers, including `common/helper/JsonHelper.cpp`. |
| `libCppMcp/private/common/` | Reusable internal headers shared by client/server implementations but not installed as public API. |
| `tests/cpp/server_fixture/` | C++ fixture server used by pytest. Add exposed behavior here for integration coverage. |
| `tests/python/test_test_mcp_server.py` | Main integration harness and basic end-to-end tests. |
| Focused `tests/python/test_mcp_protocol_meta.py`, `test_mcp_surfaces.py`, `test_mcp_mrtr_tasks.py`, and `test_mcp_security_limits.py` | Protocol/spec coverage tests for implemented methods. |
| `examples/bash_shell/server/` | Reference application server. Update when public API changes. |
| `docs/` | Tutorials and architecture docs. Update when behavior or public APIs change. |

Start by finding the public header for the concept you are changing, then read
the matching `.cpp` implementation.

### Declaration-only headers

Project headers contain declarations only. Do not define methods, free
functions, variables, templates, defaulted special members, or helper logic in
`.h`/`.hpp` files. Put each implementation in the matching `.cpp` file under
the corresponding `src/` path. The style gate rejects new header
implementations before clang-tidy runs.

The client has one event-driven implementation at
`libCppMcp/src/client/MCPClient.cpp`. Application integration belongs in
the `MCPClient` event callback; do not add parallel handler registries, blocking
response routers, or cache-hook subclass APIs.

Examples:

- Tool public API: `libCppMcp/include/server/Rpc/Tool.h`
- Tool implementation: `libCppMcp/src/server/Rpc/Tool.cpp`
- Tool method routing: `libCppMcp/src/server/Handler/ToolsHandler.cpp` plus `ToolsTaskHandler.cpp` and `ToolsRegistry.cpp`
- Server facade: `libCppMcp/include/server/MCPServer.h`
- Server implementation: `libCppMcp/src/server/MCPServer.cpp`

### Namespace policy

Namespaces track the folder tier, so a symbol's namespace tells you where it
lives (and vice versa). When declaring a class or struct:

- `common/` and `private/common/` → `namespace CppMcp` (shared client/server
  protocol types such as `MCPDefines`, `MCPJson`, and `MRTR`).
- `server/` and `private/server/` → `namespace CppMcpServer`.
- `client/` and `private/client/` → `namespace CppMcpClient`.

Server or client code may still *reference* shared `CppMcp::` types (for
example `CppMcp::CreateMessageParams`); the rule governs where a type is
**declared**, not where it is used.

---

## Chapter 4 — The main layers

The server is easiest to understand as layers:

```mermaid
flowchart TD
    BYTES[Bytes / HTTP request] --> TRANSPORT[Transport]
    TRANSPORT --> WIRE[McpWireProtocol + JSON-RPC validation]
    WIRE --> SERVER[MCPServer]
    SERVER --> AUTH[Auth + rate limit + protocol admission]
    AUTH --> WCTX[WireRequestContext]
    WCTX --> BUILTIN[Private WireMethodHandler]
    WCTX --> PUBLIC[Typed public MethodHandler]
    BUILTIN --> OBJECT[Tool / Resource / Prompt / Provider]
    OBJECT --> RESULT[Result JSON]
    PUBLIC --> RESULT
    RESULT --> RESPONSE[JSON-RPC response or SSE stream]
```

Each layer has an authoritative responsibility:

- **Transport**: bytes, HTTP headers, auth callbacks, origin checks, SSE stream
  delivery, stdio framing.
- **Wire protocol helpers**: JSON-RPC and MCP envelope shapes.
- **MCPServer**: handler registry, request context, capability admission,
  discovery metadata, subscriptions, progress state, and dispatch.
- **Private `WireMethodHandler` subclasses**: built-in MCP validation, parsed
  wire JSON, registry lookup, and typed application-object conversion.
- **Public `MethodHandler` subclasses**: extension-defined methods receiving a
  typed `RequestContext` and serialized `params_jsonObj`.
- **MCP objects**: application behavior (`Tool::execute`, `Resource::read`,
  `Prompt::get`, completion provider logic).

Do not duplicate validation across layers. Put checks at the component that owns
the invariant.

---

## Chapter 5 — `MCPServer` facade and `Impl`

`MCPServer` is the public facade. Its implementation lives in `MCPServer::Impl`.
The intended pattern is:

```cpp
ReturnType MCPServer::publicMethod(args...) {
  return impl_->publicMethod(args...);
}
```

Facade methods should not grow business logic. Keeping logic in `Impl` makes the
public class small, reduces header churn, and keeps implementation details out
of embedder-facing code.

`MCPServer::Impl` owns or coordinates:

- selected transport;
- built-in handlers;
- custom method handlers;
- server metadata and experimental capabilities;
- auth and rate limiter access;
- request parsing and dispatch;
- progress-token state;
- subscription fanout.

When adding a new public `MCPServer` API:

1. Add the declaration to `libCppMcp/include/server/MCPServer.h`.
2. Add a pure forwarding facade method in `MCPServer.cpp`.
3. Add the actual implementation to `MCPServer::Impl`.
4. Add tests and docs.

---

## Chapter 6 — PIMPL rule for public classes

Many public classes use PIMPL:

- `MCPServer`
- `MethodHandler`
- `RpcBase`
- `Tool`
- `Resource`
- `ResourceTemplate`
- `Prompt`
- `CompletionProvider`
- built-in handlers such as `ToolsHandler`, `ResourcesHandler`,
  `PromptsHandler`, `CompletionHandler`
- auth/JWT/JWKS helpers

If a class has `impl_`, facade methods should forward to `impl_` rather than
implementing logic directly. This applies even when the method is not public.

Good pattern:

```cpp
std::string Tool::getTitle() const {
  return impl_->getTitle();
}
```

Avoid:

```cpp
std::string Tool::getTitle() const {
  if (!impl_)
    return "";
  return impl_->title;
}
```

Constructors must create required internal state. If a pointer is guaranteed
after construction or binding, use `assert` at the boundary rather than adding
repeated defensive null checks in every caller.

---

## Chapter 7 — Two method-handler boundaries

There are two deliberately separate handler bases:

- `WireMethodHandler` is private. Built-in MCP handlers receive the parsed
  request DOM and `WireRequestContext`, then enforce exact protocol schemas.
- `MethodHandler` is public. Applications use it only for extension-defined
  JSON-RPC methods. It receives a typed `RequestContext` and neutral serialized
  params, then returns a serialized result object or `JsonRpcError`.

Embedders register standard MCP objects through `MCPServer::registerObject`;
the server routes each object to the matching private built-in handler.

Object-surface handlers (fed by `registerObject`):

- `ToolsHandler`: `tools/list`, `tools/call`, `tasks/get`, `tasks/update`,
  `tasks/cancel`.
- `ResourcesHandler`: `resources/list`, `resources/read`,
  `resources/templates/list`.
- `PromptsHandler`: `prompts/list`, `prompts/get`.
- `CompletionHandler`: `completion/complete`.

Protocol-plumbing handlers:

- `DiscoverHandler`: `server/discover`.
- `SubscriptionsHandler`: `subscriptions/listen` and subscription fanout.
- `NotificationsHandler`: `notifications/cancelled` and notification plumbing.

Handler responsibilities:

1. Validate method-specific params.
2. Snapshot registries under locks, then release locks before calling user code.
3. Convert C++ object metadata into MCP wire JSON.
4. Convert normal domain failures to method results when appropriate.
5. Return JSON-RPC errors for protocol/method validation failures.

Handlers should not parse transport headers or authenticate users. That belongs
to the transport/server admission layers.

Public extension handlers must also:

1. parse `params_jsonObj` with the application's chosen JSON library only when
   the method needs arbitrary JSON;
2. return a serialized JSON-object `std::string` for success or
   `CppMcp::JsonRpcError` for a protocol error;
3. use typed `RequestContext` fields such as `requestId`, `progressToken`,
   `protocolVersion`, `clientInfo`, `clientCapabilities`, `logLevel`, and
   `grantedScopes`;
4. never construct a JSON-RPC envelope—the server supplies the request id,
   version, `resultType`, and server metadata.

---

## Chapter 8 — Request flow in detail

A normal request moves through these steps:

1. Transport receives one JSON-RPC object.
2. HTTP transport validates method/version/name headers when applicable.
3. Transport runs authentication and authorization callbacks.
4. Transport stamps the trusted principal into internal request metadata.
5. `MCPServer::handleRequest` validates the JSON-RPC/MCP envelope.
6. `MCPServer` parses private `WireRequestContext` from `_meta` and converts a
   typed `RequestContext` only for public extension handlers.
7. `MCPServer` checks protocol version and required capabilities.
8. The registered handler runs. Rate limiting has already happened at the
   transport admission boundary.
10. The result is finalized into a JSON-RPC response envelope.
11. Progress state for completed non-task requests is cleared.
12. The transport sends JSON or finishes the SSE stream.

When debugging request behavior, identify which step owns the failure before
changing code. For example:

- Bad JSON belongs to codec/transport handling.
- Header/body mismatch belongs to HTTP transport admission.
- Missing `_meta` belongs to server protocol admission.
- Unknown tool name belongs to `ToolsHandler`.
- Domain failure inside the tool belongs to the tool result.

---

## Chapter 9 — Transports

Server transports derive from `CppMcpServer::Transport`.

For a deeper guide to the base `Transport`, `PocoTransport`, `StdioTransport`,
SSE stream routing, admission order, and common transport-change pitfalls, read
[Server Transport Internals in `libCppMcp`](02_transport_internals.md).

Built-in transports:

- `StdioTransport`: newline-delimited JSON-RPC objects over stdin/stdout.
- `PocoTransport`: Streamable HTTP POST endpoint with JSON or SSE responses.

Transport responsibilities include:

- framing bytes into single JSON-RPC objects;
- rejecting JSON-RPC batches;
- enforcing HTTP Origin policy for local hardening;
- validating HTTP MCP routing headers;
- running auth callbacks;
- managing request-scoped and subscription SSE streams;
- delivering messages emitted through `MCPServer::sendNotification`.

Transports should not know how a Tool works. They should not inspect tool
schemas except where HTTP routing headers require generic method/name/param
matching.

---

## Chapter 10 — Wire protocol helpers

`McpWireProtocol` is implemented across `McpWireProtocol.cpp`,
`McpWireContent.cpp`, and `McpWireRequest.cpp`; common JSON framing remains in
`MCPJson`.

Use these helpers when adding new method paths so response envelopes and error
shapes stay consistent.

Common error boundaries:

- Parse error: invalid JSON bytes.
- Invalid request: not a valid JSON-RPC request object.
- Method not found: no registered handler.
- Invalid params: malformed method params or missing required `_meta`.
- Header mismatch: HTTP routing headers disagree with body.
- Missing required client capability: request did not declare a needed feature.
- Unsupported protocol version: `_meta` names a version this server does not
  support.

Do not invent new error shapes unless the spec or a clearly documented extension
requires one.

---

## Chapter 11 — Registries and snapshots

Handlers own registries for tools, resources, prompts, templates, and completion
providers. Registries are protected by mutexes.

The standard pattern is:

1. Lock the registry.
2. Copy pointers into a snapshot vector.
3. Unlock.
4. Iterate the snapshot and call user code.

This avoids iterator invalidation and prevents user code from running while a
registry mutex is held.

When adding a registry mutation:

- bind or unbind the object's non-owning server pointer through `RpcBase` as
  needed;
- update object-specific rate-limit rules if applicable;
- broadcast the correct list-changed notification only for the changed surface;
- avoid sending broad notifications to unrelated subscribers.

---

## Chapter 12 — Notifications and subscriptions internals

There are two delivery modes:

1. **Request-scoped delivery**: progress or inline messages on the current
   request stream, keyed by request id.
2. **Subscription delivery**: out-of-band notifications on a stream opened by
   `subscriptions/listen`, keyed by subscription id.

`SubscriptionsHandler` owns subscription matching. It should treat unknown or
empty capability keys as no-op. Callers should pass explicit capability keys
such as `CppMcp::kCapabilityTools`, `CppMcp::kCapabilityResources`, or
`CppMcp::kCapabilityPrompts` rather than asking subscription code to infer the
surface from a method name.

Progress state is scoped by request stream and progress token. It enforces
monotonic increase and is cleared when the request completes. Be careful not to
reuse stale progress state across requests.

---

## Chapter 13 — Tasks internals

Task support is implemented through `ToolsHandler` and `TaskManager`.

Important rules:

- A tool must opt into task support via `Tool::Params::taskSupport`.
- The current request must declare the `io.modelcontextprotocol/tasks`
  extension.
- Optional task-capable tools can still run synchronously when the client does
  not declare the extension.
- Tasks are scoped to the authenticated principal.
- Task work must not emit or retain progress/logging notification state; clients
  observe Tasks through `tasks/get` and `notifications/tasks`.

When modifying task behavior, test:

- task creation result shape;
- `tasks/get` owner isolation;
- `tasks/update` for MRTR continuation;
- `tasks/cancel`;
- `notifications/tasks` subscription routing;
- cleanup after completed, failed, or cancelled tasks.

---

## Chapter 14 — MRTR internals

MRTR helpers live in `libCppMcp/include/common/MRTR.h` and
`libCppMcp/src/common/MRTRTypesJson.cpp`. Public structures are neutral typed
models; all wire parsing and serialization remains private.

The server primitive returns an `input_required` result. The framework validates
the complete result before sending it:

- malformed input requests fail the application result;
- sampling requires the current request to declare sampling;
- sampling Tools require `sampling.tools`;
- Form and URL elicitation require their matching client mode declarations;
- roots require the current request to declare roots;
- one invalid entry rejects the complete result rather than silently dropping
  part of the application response.

When adding MRTR features, keep built-in client-owned methods out of
server-initiated request routing. Standard sampling, elicitation, and roots
flows belong in MRTR.

---

## Chapter 15 — Authentication, authorization, and principal handling

Authentication answers “who is calling?” Authorization answers “is this caller
allowed to do this?”

In this codebase:

- HTTP OAuth/JWT validation runs in transport/admission code.
- Custom auth callbacks run at the transport boundary.
- The transport stamps a trusted principal into internal metadata.
- `MCPServer` parses that into the private wire context and copies it into
  public `RequestContext::principal` when invoking an extension handler.
- Handlers and managers use the principal for task/resource/rate-limit
  isolation.

Never trust a principal supplied in normal client params. If code needs identity,
use the server-stamped principal in `RequestContext` or `InputContext`.

---

## Chapter 16 — Rate limiter internals

`RateLimiter` is server-owned and configured through `MCPServer::rateLimiter()`.

Rule resolution order:

1. object-specific rule;
2. method rule;
3. default rule.

Object-specific keys are derived from method params:

- tool name for `tools/call`;
- resource URI for `resources/read`;
- prompt name for `prompts/get`;
- completion ref object key for `completion/complete`.

Rate limiting runs before expensive handler work. When adding a new method that
can be expensive, decide whether it needs a method/object key and add tests for
admission failure shape.

---

## Chapter 17 — JSON Schema validation

`libCppMcp` uses `jsoncons` and JSON Schema 2020-12 validation for supported
schema shapes. Tool input schemas and output schemas should be validated at
registration and/or call boundaries as appropriate.

Contributor guidelines:

- Reject invalid schemas at registration when possible.
- Return `Invalid params` for invalid call arguments.
- Keep schema validation errors understandable for test assertions.
- Update tests when adding support for new schema keywords or formats.

External reference: [JSON Schema](https://json-schema.org/).

---

## Chapter 18 — Testing strategy

Run tests from the repository root:

```bash
./build.sh
```

```bash
python3 -m pytest -q \
  tests/python/test_test_mcp_server.py \
  tests/python/test_mcp_protocol_meta.py \
  tests/python/test_mcp_surfaces.py \
  tests/python/test_mcp_mrtr_tasks.py \
  tests/python/test_mcp_security_limits.py \
  tests/python/test_bash_shell_mcp_server.py \
  tests/python/test_mcp_client.py
```

```bash
git diff --check
```

Use targeted tests while developing, but run the full relevant suite before
finishing. If a change affects public server behavior, update or add coverage in
the matching focused protocol module. If it affects the test fixture server's
exposed behavior, update the matching file under `tests/cpp/server_fixture/src/`. If it affects the
reference app, update `examples/bash_shell/server` and its tests.
For a step-by-step guide to adding new fixture behavior and pytest coverage, see
[Expanding the `libCppMcp` Test Suite](08_expanding_test_suite.md).

Good tests usually assert both:

- the successful wire shape;
- the failure mode for missing capabilities, invalid params, auth denial, or
  ownership mismatch.

---

## Chapter 19 — Documentation update rules

When a change affects public behavior, update docs in the same change.

Update:

- the feature tutorial when user-facing API or behavior changes;
- `01_server_architecture.md` when request flow or layering changes;
- this internals tutorial when contributor rules or major code paths change;
- `README.md` when the list of exposed features or tutorials changes;
- `Todo.md` when a tracked gap is completed or discovered.

Write for beginners. Assume the reader does not know MCP terminology yet. Start
with the simple model, then add advanced details.

---

## Chapter 20 — Contributor checklist

Before starting a server internals change:

1. Read the relevant public header.
2. Read the matching implementation file.
3. Read the tests that cover that surface.
4. Check the MCP draft spec and relevant SEPs.
5. Decide which layer owns the invariant you are changing.

While implementing:

1. Keep PIMPL facade methods as pure forwards.
2. Prefer explicit capability keys over method-name inference.
3. Avoid duplicate guard checks across caller/callee boundaries.
4. Assert guaranteed internal pointers at construction/binding boundaries.
5. Snapshot registries before calling user code.
6. Keep public API names aligned with stateless terminology: principal, owner,
   request, subscription, task; avoid protocol “session” wording unless it is an
   application-level object such as a shell session.

Before finishing:

1. Build.
2. Run targeted tests for the changed area.
3. Run the full relevant pytest command.
4. Run `git diff --check`.
5. Update docs.
6. Search for stale compatibility wording if you removed old behavior.

---

## Chapter 21 — Specification and external references

Pinned local MCP specification (relative to the conventional sibling checkout):

- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/`

High-value local spec files:

- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/server/discover.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/server/tools.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/server/resources.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/server/prompts.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/server/utilities/completion.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/patterns/progress.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/patterns/subscriptions.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/patterns/mrtr.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/transports/stdio.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/transports/streamable-http.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/authorization/index.mdx`

Relevant local SEPs:

- `~/develop/modelcontextprotocol/docs/seps/2243-http-standardization.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2322-MRTR.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2567-sessionless-mcp.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2575-stateless-mcp.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2663-tasks-extension.mdx`

External references:

- [Model Context Protocol](https://modelcontextprotocol.io/)
- [JSON-RPC 2.0 Specification](https://www.jsonrpc.org/specification)
- [JSON Schema](https://json-schema.org/)
- [OAuth 2.0](https://oauth.net/2/)
- [RFC 6750 Bearer Token Usage](https://www.rfc-editor.org/rfc/rfc6750)
