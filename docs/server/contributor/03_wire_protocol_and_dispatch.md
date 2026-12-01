# Wire Protocol, Request Context, and Dispatch Internals

## Beginner orientation — MCP, the spec, and dispatch

MCP uses JSON-RPC 2.0 envelopes: requests have `method` and `id`, notifications
have `method` and no `id`, and responses contain `result` or `error`. The MCP
draft **2026-07-28** adds stateless metadata in `params._meta`. Dispatch is the
server process of validating that envelope, building `RequestContext`, finding
the registered handler, and finalizing the response.

- **Why this document matters:** dispatch is where malformed protocol input is
  separated from method-specific validation and user code.
- **What this document covers:** JSON-RPC validation, `_meta`, method registry,
  `server/discover`, capability checks, error construction, and exceptions.
- **How to use it:** read it before adding methods, changing error shapes, or
  modifying request context parsing.

This tutorial explains how a parsed JSON value becomes an MCP handler method in
`libCppMcp`. It is for contributors who will modify JSON-RPC validation,
request context parsing, discovery, method registration, or dispatch behavior.

Read this after:

- [Contributor start here](00_start_here_for_contributors.md)
- [Server architecture](01_server_architecture.md)
- [Transport internals](02_transport_internals.md)

---

## Chapter 1 — The dispatch contract

By the time server dispatch begins, the transport has already done byte-level
work:

1. read a stdio line or HTTP body;
2. parsed JSON;
3. rejected JSON-RPC batches;
4. optionally checked HTTP routing headers;
5. authenticated and authorized at the transport boundary;
6. stamped the trusted principal into internal `_meta`;
7. applied transport-side rate-limit admission.

`MCPServer` then owns protocol-level dispatch:

1. validate JSON-RPC shape;
2. parse request metadata into private `WireRequestContext`;
3. enforce protocol-version and capability rules;
4. find the private built-in or public extension handler;
5. invoke the handler;
6. finalize the JSON-RPC response envelope;
7. clean up request-scoped progress state when appropriate.

The key rule is: **transports frame and admit; `MCPServer` dispatches; handlers
implement method semantics.**

```mermaid
sequenceDiagram
    participant T as Transport
    participant S as MCPServer
    participant R as Method registry
    participant W as WireMethodHandler
    participant E as MethodHandler

    T->>S: message_handler(request)
    S->>S: validate JSON-RPC envelope
    S->>S: parse WireRequestContext from _meta
    S->>S: check protocol version/capabilities
    S->>R: lookup ctx.method
    alt built-in MCP method
        R-->>S: private WireMethodHandler
        S->>W: handle(wire context, request DOM)
        W-->>S: result/error DOM
    else extension-defined method
        R-->>S: public MethodHandler
        S->>S: convert typed RequestContext and object-string params
        S->>E: handle(context, params)
        E-->>S: object string or JsonRpcError
    end
    S->>S: finalize response envelope
    S-->>T: JSON-RPC response
```

---

## Chapter 2 — Key files

| File | Responsibility |
| --- | --- |
| `libCppMcp/src/server/MCPServer.cpp` | Central dispatch, handler registry, request context, progress state, notification fanout. |
| `libCppMcp/include/server/MCPServer.h` | Public facade, including `registerObject`/`unregisterObject` object routing. |
| `libCppMcp/include/server/Handler/RequestContext.h` | Per-request summary parsed from `_meta`. |
| `libCppMcp/include/server/Handler/MethodHandler.h` | JSON-neutral public extension-method abstraction and server-bound helper APIs. |
| `libCppMcp/src/server/Handler/MethodHandler.cpp` | Public extension-handler binding and typed notification/progress forwarding. |
| `libCppMcp/private/server/Handler/WireMethodHandler.h` | Private parsed-JSON base for built-in MCP handlers. |
| `libCppMcp/private/server/Handler/WireRequestContext.h` | Private parsed wire context for built-in handlers. |
| `libCppMcp/private/server/Transport/McpWireProtocol.h` | JSON-RPC/MCP envelope helpers and error builders. |
| `libCppMcp/src/server/Transport/McpWireProtocol.cpp` | JSON-RPC classification, admission, and response construction. |
| `libCppMcp/src/server/Transport/McpWireContent.cpp` | MCP content-block validation. |
| `libCppMcp/src/server/Transport/McpWireRequest.cpp` | Pagination, MRTR retry parsing, and request-parameter helpers. |
| `libCppMcp/private/common/MCPJson.h` / `src/common/MCPJson.cpp` | Private cross-side JSON-RPC, URI, RFC 6570 URI-template, and `_meta` key validation. |
| `libCppMcp/include/common/MCPTypes.h` / `src/common/MCPTypes.cpp` | JSON-library-neutral capability views and shared protocol value types. |
| `libCppMcp/private/common/MCPTypesJson.h` / `src/common/MCPTypesJson.cpp` | Private strict conversion between neutral types and the internal `jsoncons` wire model. |
| `libCppMcp/src/server/Rpc/MCPJsonValidation.cpp` | Server object validation, including `RequestMetaObject`, implementation metadata, icons, annotations, and application `_meta` sanitation. |
| `libCppMcp/src/server/Handler/DiscoverHandler.cpp` | `server/discover` method implementation. |
| `libCppMcp/src/server/Handler/NotificationsHandler.cpp` | `notifications/cancelled` routing. |

When changing a method name or capability string, update `MCPDefines` first and
then fix every handler/test that consumes it.

---

## Chapter 3 — JSON-RPC validation boundaries

`McpWireProtocol` owns JSON-RPC envelope validation. It checks things such as:

- the message is an object;
- `jsonrpc` is `"2.0"`;
- request ids are valid JSON-RPC string/number/null shapes where allowed;
- requests have a string `method`;
- notifications have no `id`;
- responses have either `result` or `error`, not both.

Contributors should keep envelope checks generic. Do not add `tools/call`
argument rules to JSON-RPC validation. Method-specific validation belongs in the
matching handler.

Good split:

| Check | Owner |
| --- | --- |
| JSON parse failed | Transport/codec |
| JSON-RPC object shape | `McpWireProtocol` |
| `_meta.protocolVersion` missing | `MCPServer` protocol admission |
| `tools/call.params.name` missing | `ToolsHandler` |
| Tool argument schema mismatch | `ToolsHandler` + `JsonSchemaValidator` |
| Tool domain failure | Tool result with `isError: true` |

---

## Chapter 4 — Request contexts

The dispatcher first creates private `WireRequestContext`, which retains parsed
JSON values needed by built-in protocol handlers. A public extension handler
receives a converted `RequestContext` instead. Standard Tool, Prompt, and
Resource callbacks receive the smaller shared `InputContext`.

Public `RequestContext` contains:

- `method`: JSON-RPC method name;
- `streamKey`: internal response-stream key derived from the request id;
- optional typed `requestId`;
- optional typed `progressToken`;
- `protocolVersion`;
- optional typed `clientInfo`;
- typed `clientCapabilities` for this request;
- optional typed `logLevel`;
- `additionalMeta`, which preserves unknown/extension `_meta` values as owned
  serialized arbitrary JSON strings;
- authenticated `principal` stamped by the transport;
- `grantedScopes` plus the `hasScope(...)` helper.

The typed context prevents extension handlers from depending on the internal
JSON DOM. If an extension needs client capability data, use the current
`RequestContext`; never cache capabilities from an earlier request.

Response finalization (`McpWireProtocol::finalizeResponseEnvelope`) stamps
`resultType: "complete"` onto any success result that lacks an explicit
discriminator (it never overwrites `task`/`input_required`). Cacheable handlers
add `ttlMs`/`cacheScope` via `applyCacheHints`. The dispatcher also stamps
`result._meta["io.modelcontextprotocol/serverInfo"]` on every successful
response while preserving other `_meta` values. On Streamable HTTP the transport
maps protocol-level JSON-RPC error codes to HTTP status: `-32601`→404,
`-32020`/`-32021`/`-32022`→400; in-band tool errors and other results stay 200.

`subscriptions/listen` is the intentional exception to immediate response
delivery. A valid listen request emits the acknowledgement notification and
keeps the request open. An invalid listen request returns its error normally.
The final success result is reserved for later graceful server teardown.

---

## Chapter 5 — Protocol-version admission

MCP 2026-07-28 requires every request, including `server/discover`, to carry a
valid `RequestMetaObject` in `params._meta`. Protocol version and client
capabilities are required. `clientInfo` is optional, although clients SHOULD
include it.

Admission should distinguish:

- missing or malformed `_meta`, protocol version, capabilities, client info,
  log level, progress token, or metadata key: invalid params;
- unsupported protocol version: `UnsupportedProtocolVersion` with supported
  versions in error data;
- malformed HTTP protocol-version header: `HeaderMismatch` at the HTTP
  transport layer;
- HTTP header version that disagrees with `_meta`: `HeaderMismatch`.

Keep HTTP header checks in `PocoTransport`; keep JSON body protocol admission in
`MCPServer`.

On Streamable HTTP, malformed per-request metadata returns HTTP `400` with
JSON-RPC `-32602`. Ordinary method-level `-32602` errors, such as an unknown
Tool name, remain JSON-RPC errors in an HTTP `200` response.

---

## Chapter 6 — Method registration

Built-in handlers derive from private `WireMethodHandler`. They are registered
in `wire_method_handlers_` and may consume parsed request JSON:

```cpp
ToolsHandler::ToolsHandler()
    : WireMethodHandler({"tools/list", "tools/call"}) {}

bool ToolsHandler::handle(const WireRequestContext &ctx, ...) {
  return ctx.method == "tools/list" ? handleToolsList(...)
                                    : handleToolsCall(...);
}
```

Public extension handlers derive from `MethodHandler`, declare method names in
their constructor, and are stored separately in
`extension_method_handlers_`. Registration rejects any extension method that
collides with a built-in method.

```mermaid
flowchart TD
    BUILTIN[WireMethodHandler constructor] --> WNAMES[methodNames]
    WNAMES --> PRIVATE[wire_method_handlers_]
    EXT[MethodHandler constructor] --> ENAMES[methodNames]
    ENAMES --> REGISTER[MCPServer::registerMethodHandler]
    REGISTER --> PUBLIC[extension_method_handlers_]
    PRIVATE --> DISPATCH[handleRequest lookup]
    PUBLIC --> DISPATCH
```

When adding a built-in method:

1. Add the method enum/string constant.
2. Add the method to the handler constructor and its `handle()` dispatch.
3. Add protocol admission rules if the method has required client capabilities.
4. Add tests for success and invalid params.
5. Add docs for users and contributors.

---

## Chapter 7 — Public extension return values

A public extension handler receives:

```cpp
CppMcpServer::MethodHandler::Result handle(
    const CppMcpServer::RequestContext &ctx,
    const std::string &params_jsonObj);
```

`params_jsonObj` contains the method params with protocol `_meta` removed.
Parse it with the application's chosen JSON library only when the
extension needs arbitrary fields.

Return one of:

- `std::string` containing one serialized result object;
- `CppMcp::JsonRpcError` containing code, message, and optional serialized
  error data.

The server rejects malformed serialized JSON, non-object success values,
non-string `resultType`, and malformed result `_meta`. It adds
`resultType: "complete"` when absent, stamps server metadata, and constructs the
JSON-RPC envelope. Extension code must not return an envelope or choose the
response id.

Private `WireMethodHandler` keeps its internal bool/response/result contract
because built-in protocol handlers need direct parsed-wire control. Do not
expose that contract in installed headers.

---

## Chapter 8 — `server/discover`

`DiscoverHandler` asks `MCPServer::Impl` to build the discover result from live
server state:

- `_meta.io.modelcontextprotocol/serverInfo` from immutable `MCPServer`
  metadata (also stamped on every other success result);
- supported protocol versions;
- capabilities based on registered handlers/objects;
- experimental capabilities;
- optional server instructions;
- cache metadata.

Discovery is data-driven. For example, `capabilities.tools` appears when tools
exist; `resources`, `prompts`, and `completions` appear only when their
registries have matching objects; task extension capability appears when at
least one task-capable tool is registered. Empty servers advertise an empty
capabilities object rather than unusable method surfaces.

Contributor rules:

- Do not make discovery create session state.
- Do not advertise capabilities for removed/deprecated surfaces.
- Keep capability keys in `MCPDefines` constants.
- Update discovery tests whenever capability advertisement changes.

---

## Chapter 9 — Capability checks

Client capabilities are request-scoped, so the checks live on `RequestContext`
as member methods:

- `ctx.clientSupportsRoots()`
- `ctx.clientSupportsSampling()`
- `ctx.clientSupportsSamplingTools()`
- `ctx.clientSupportsElicitation()`
- `ctx.clientSupportsTasks()`

Use these inside handlers instead of manually digging through JSON every time.
If you add a new extension capability, add one central `RequestContext` method
and tests.

Failure shape for missing required capability should be
`MissingRequiredClientCapability` where the spec requires the client to opt in.

---

## Chapter 10 — Error response construction

Prefer `McpWireProtocol` helpers for JSON-RPC errors. This keeps shapes
consistent across handlers.

Common patterns:

- parse error: no request id, code `-32700`;
- invalid request: bad JSON-RPC shape, code `-32600`;
- method not found: no handler, code `-32601`;
- invalid params: malformed params, code `-32602`;
- internal error: unexpected exception, code `-32603`;
- resource not found: resource URI not found;
- header mismatch: HTTP body/header disagreement;
- unsupported version: unsupported MCP version;
- missing capability: current request cannot use the feature.

Do not throw from normal validation paths just to create an error. Build the
error response intentionally so tests can assert its code and data.

---

## Chapter 11 — Exceptions during dispatch

The base `Transport` worker catches exceptions that escape the message handler
and converts them into internal JSON-RPC errors when the original message has a
valid id. Notifications and malformed no-id messages do not receive exception
responses.

Handlers should still catch predictable domain errors and convert them to
meaningful JSON-RPC errors or method results. The transport-level catch is a
last-resort safety net, not normal control flow.

---

## Chapter 12 — Adding a new built-in method checklist

1. Confirm the method belongs in server protocol rather than a custom extension
   or Tool.
2. Add/verify constants in `MCPDefines`.
3. Decide whether it belongs in an existing handler or a new internal handler.
4. Register the handler method in the handler constructor.
5. Validate params at the handler boundary.
6. Use snapshots before calling user-provided objects.
7. Use `RequestContext` for principal/capability/progress state.
8. Use `McpWireProtocol` helpers for errors.
9. Add stdio and HTTP coverage when transport behavior differs.
10. Update discovery if the method affects server capabilities.
11. Update docs and examples.
