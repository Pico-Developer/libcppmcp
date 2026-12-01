# Server Architecture in `libCppMcp`

## Beginner orientation — MCP, the spec, and architecture

MCP is a protocol for letting a client discover and call server-provided
capabilities in a standard way. `libCppMcp` maps that protocol into C++ layers:
transports, wire validation, `MCPServer`, method handlers, and user-defined MCP
objects. The target spec is the MCP draft **2026-07-28**, which is stateless and
therefore makes each request self-describing through `params._meta`.

- **Why this document matters:** architecture explains why responsibilities are
  split across transports, server dispatch, handlers, and objects.
- **What this document covers:** the end-to-end request path, ownership,
  threading, capability discovery, subscriptions, tasks, MRTR, auth, and rate
  limiting.
- **How to use it:** read it before changing cross-cutting behavior, then use
  subsystem-specific contributor docs for implementation details.

This tutorial explains the server-side architecture of `libCppMcp` for the MCP
draft **2026-07-28** stateless protocol. It starts with the smallest useful
mental model, then incrementally adds transports, discovery, request context,
method dispatch, authentication, subscriptions, progress, tasks, MRTR, rate
limiting, and extension points.

The goal is not only to show **what** classes exist, but also **why** each layer
exists and **how** a request moves through the server.

### Current implementation map

Use this map when you need code rather than conceptual background:

| Responsibility | Primary implementation |
| --- | --- |
| Public facade and request dispatch | `MCPServer.cpp` |
| JSON-RPC/envelopes | `McpWireProtocol.cpp` |
| Content validation | `McpWireContent.cpp` |
| Pagination, params, and MRTR retry parsing | `McpWireRequest.cpp` |
| Tool calls | `ToolsHandler.cpp` |
| Tasks | `ToolsTaskHandler.cpp` and `TaskManager.cpp` |
| Tool registry and cancellation | `ToolsRegistry.cpp` |
| HTTP stages and SSE selection | `PocoTransport.cpp` |
| Shared SEP-2243 routing extraction | `MCPHttpHeaders.cpp` |
| Server-only continuation-state crypto | `RequestStateProtection.cpp` |

Built-in handlers are private classes with direct private state. Public
ABI-facing classes retain strict PIMPL facades.

MCP 2026-07-28 is stateless. Every request brings its own protocol version,
client information, client capabilities, and optional log level in
`params._meta`. Long-lived behavior is modeled explicitly with request ids,
subscription ids, task ids, resource URIs, and application-owned identifiers.

---

## Chapter 1 — The smallest useful picture

At the center of the server is the `MCPServer` facade. Application code creates
one `MCPServer`, registers Tools/Resources/Prompts or custom method handlers,
optionally enables authentication/rate limiting, and then starts a transport.

If you are new to MCP, think of the server as a catalog plus an execution
engine:

- the **catalog** describes what the server can do: which tools exist, which
  resources can be read, which prompts can be rendered, and which optional
  extensions are available;
- the **execution engine** receives one JSON-RPC request at a time, validates it,
  runs the matching handler, and sends back a JSON-RPC response;
- the **transport** is only the delivery mechanism. It moves bytes between the
  client and the server, but it does not decide what a Tool or Resource means.

The smallest useful application therefore has only three steps:

1. construct the server;
2. register at least one MCP surface, such as a Tool;
3. start the selected transport.

```cpp
CppMcpServer::ServerCreateInfo info;
info.implementation.name = "example-server";
info.implementation.version = "1.0.0";
CppMcpServer::MCPServer server(std::move(info));

server.registerObject(std::make_shared<MyTool>());
server.registerObject(std::make_shared<MyResource>());
server.registerObject(std::make_shared<MyPrompt>());

server.start();
```

### Why this shape?

The public API keeps embedders focused on MCP concepts:

- `MCPServer` owns transport, discovery metadata, admission checks, and method
  dispatch. It also exposes the single `registerObject` / `unregisterObject`
  entry point that routes each object to the correct registry by its runtime
  type.
- Built-in handlers (`ToolsHandler`, `ResourcesHandler`, `PromptsHandler`,
  `CompletionHandler`, `DiscoverHandler`, `SubscriptionsHandler`, and
  `NotificationsHandler`) are internal implementation detail. Embedders never
  touch them directly; registration and protocol plumbing are reached through
  `MCPServer` APIs.
- `Tool`, `Resource`, `ResourceProvider`, `ResourceTemplate`, and `Prompt` are
  the primitive objects applications usually write.
- `Transport` hides stdio vs Streamable HTTP framing.

This split also keeps the code testable. A Tool can be tested as normal C++
application code. A handler can be tested with JSON objects. A transport can be
tested with bytes, headers, and streams. `MCPServer` is the place where those
pieces meet.

```mermaid
flowchart LR
    APP[Application code] --> PRIM[Tool / Resource / Prompt]
    PRIM --> SERVER["MCPServer.registerObject()"]
    SERVER --> HANDLER[Built-in handler]
    HANDLER --> TRANSPORT[Transport]
    TRANSPORT --> CLIENT[MCP client]
```

### What happens at startup?

The constructor selects a transport, binds callbacks into that transport, and
registers built-in handlers:

```mermaid
flowchart TD
    APP[Application main] --> SERVER["MCPServer(ServerCreateInfo)"]
    SERVER --> TRANSPORT{transport selection}
    TRANSPORT -->|Stdio| STDIO[StdioTransport]
    TRANSPORT -->|StreamableHttp| HTTP[PocoTransport]
    TRANSPORT -->|Custom| CUSTOM[Custom Transport]

    SERVER --> DISCOVER[DiscoverHandler]
    SERVER --> TOOLS[ToolsHandler]
    SERVER --> RES[ResourcesHandler]
    SERVER --> PROMPTS[PromptsHandler]
    SERVER --> COMP[CompletionHandler]
    SERVER --> SUBS[SubscriptionsHandler]
    SERVER --> NOTIF[NotificationsHandler]

    TOOLS --> TOOL[Tool objects]
    RES --> RESOURCE[Resources / Providers / Templates]
    PROMPTS --> PROMPT[Prompt objects]
```

### How it maps to code

- `MCPServer` is the public facade in `libCppMcp/include/server/MCPServer.h`.
- The implementation is hidden behind `MCPServer::Impl` in
  `libCppMcp/src/server/MCPServer.cpp`.
- `MCPServer::Impl::init()` creates the transport, installs callbacks, binds the
  server, and calls `registerBuiltinMethodHandlers()`.
- `registerBuiltinMethodHandlers()` constructs the built-in handler objects and
  registers their method implementations, including `DiscoverHandler` for
  `server/discover`.
- Public headers expose only the primitive object base classes (`Tool`,
  `Resource`, `Prompt`, and friends) plus `MCPServer::registerObject`. The
  handlers themselves — discovery, subscription stream routing, logging fanout,
  registration, and cancellation dispatch — all stay internal.

---

## Chapter 2 — Stateless MCP changes the core architecture

`libCppMcp` treats every MCP request as a self-contained unit. Protocol version,
client capabilities, optional client metadata, and optional log level arrive
with the request that needs them.

The key idea is simple: the server should be able to understand a request by
looking at that request. It should not need to remember what a client said on a
different request. That is why MCP places protocol metadata inside `params._meta`.

There are two layers of data in most MCP requests:

- **method params**: the domain data for the method, such as `name` and
  `arguments` for `tools/call`;
- **metadata**: the `_meta` object, which describes the client and the protocol
  view for this request.

For example, in `tools/call`, the tool name and arguments are method params,
while protocol version and client capabilities are metadata:

```json
{
  "method": "tools/call",
  "params": {
    "name": "search",
    "arguments": { "query": "mcp" },
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": { "name": "host", "version": "1" },
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

Every request, including `server/discover`, must carry this `_meta` envelope.
`clientInfo` is shown because clients SHOULD send it, but servers accept its
absence:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "method": "tools/list",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": {
        "name": "example-client",
        "version": "1.0"
      },
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

### Why a `RequestContext`?

Handlers should not repeatedly parse `_meta`, and they must not read stale state
from a different request. `MCPServer` parses `_meta` once into private
`WireRequestContext`. Built-in handlers use that parsed wire context. Public
extension handlers receive a converted, JSON-library-neutral `RequestContext`.

Public `RequestContext` is not the original request. It is a typed summary of
the fields an extension may need. Method-specific params are supplied
separately as `const std::string &params_jsonObj`.

```mermaid
flowchart LR
    REQUEST[JSON-RPC request] --> META[params._meta]
    META --> WCTX[WireRequestContext]
    WCTX --> CTX[typed RequestContext]
    CTX --> HANDLER["public MethodHandler::handle()"]
    WCTX --> BUILTIN[private WireMethodHandler]
    CTX --> CAP[Capability checks]
    CTX --> PRINCIPAL[Principal isolation]
    CTX --> PROGRESS[Progress token]
```

`RequestContext` contains:

| Field | Meaning |
|-------|---------|
| `method` | JSON-RPC method, for example `tools/call`. |
| `streamKey` | Internal response-stream key derived from the request id. |
| `requestId` | Optional typed JSON-RPC request id. |
| `progressToken` | Optional typed `_meta.progressToken`. |
| `protocolVersion` | Required MCP protocol version for every request. |
| `clientInfo` | Optional typed client implementation metadata. |
| `clientCapabilities` | Typed capabilities for this request only. |
| `logLevel` | Optional typed per-request logging threshold. |
| `additionalMeta` | Unknown or extension-defined `_meta` values as owned serialized arbitrary JSON strings. |
| `principal` | Authenticated principal stamped by the transport. |
| `grantedScopes` | OAuth scopes granted to the authenticated principal. |

### How admission works

Every request is checked for:

1. valid JSON-RPC request shape;
2. valid JSON-RPC id for requests;
3. a valid `RequestMetaObject`;
4. required `_meta.io.modelcontextprotocol/protocolVersion` and
   `_meta.io.modelcontextprotocol/clientCapabilities`;
5. support for the advertised protocol version;
6. method existence;
7. any method-specific capability requirements.

Unsupported versions return `UnsupportedProtocolVersion` (`-32022`) with
supported-version data. Missing per-request metadata returns `Invalid params`
(`-32602`). Missing required capability/extension support returns
`MissingRequiredClientCapability` (`-32021`) where the handler requires it.

The admission step protects user code. By the time a Tool or Resource runs, the
server has already answered basic protocol questions such as “is this a valid
JSON-RPC request?” and “does this request declare a supported protocol version?”

---

## Chapter 3 — Discovery is the bootstrap

The first useful client request is usually `server/discover`:

Discovery is the server's self-description. It answers questions a client needs
before deciding which features to use:

- Which MCP protocol versions does this server support?
- What is the server's implementation name and version?
- Does the server expose Tools, Resources, Prompts, Completion, Logging, or
  extensions?
- Are there human-readable instructions the host should show to users?

Discovery is comparable to asking a library for its table of contents before
opening a chapter. It does not execute a Tool or read a Resource; it gives the
client enough metadata to make good later requests.

```json
{
  "jsonrpc": "2.0",
  "id": "discover-1",
  "method": "server/discover"
}
```

The response tells the client which wire version and server features are
available:

```json
{
  "jsonrpc": "2.0",
  "id": "discover-1",
  "result": {
    "resultType": "complete",
    "supportedVersions": ["2026-07-28"],
    "capabilities": {
      "tools": { "listChanged": true },
      "resources": { "listChanged": true, "subscribe": true },
      "prompts": { "listChanged": true },
      "completions": {},
      "extensions": {
        "io.modelcontextprotocol/tasks": {}
      }
    },
    "_meta": {
      "io.modelcontextprotocol/serverInfo": {
        "name": "example-server",
        "version": "1.0.0"
      }
    }
  }
}
```

### Why `server/discover` is special

`server/discover` is a read-only metadata method. It is allowed to be minimal so
clients can learn the supported protocol version before they send full
per-request metadata. After discovery, ordinary requests still attach `_meta`.

### How the server builds capabilities

`DiscoverHandler` builds discovery data from the live server configuration:

- tool capability appears when tools are registered;
- resources/prompts advertise list-change support only when their registries
  contain objects;
- resources advertise `subscribe` when readable resources/providers exist;
- completion is advertised only when providers exist;
- the tasks extension is advertised only when a task-capable Tool exists;
- application-provided experimental capabilities are emitted under
  `capabilities.experimental_jsonObj`;
- optional server title, description, website URL, icons, and instructions are
  included when configured.

### Discovery result anatomy

| Field | Purpose |
|-------|---------|
| `supportedVersions` | Protocol versions the server accepts in request `_meta`. |
| `capabilities` | Server features the client may call. |
| `_meta.io.modelcontextprotocol/serverInfo` | Server implementation identity and optional display metadata. The dispatcher stamps this on every successful result. |
| `instructions` | Optional human-readable guidance for the client/host/user. |

The client should treat this as a snapshot. If an application registers or
unregisters Tools at runtime, list-changed notifications tell subscribed clients
to refresh the relevant lists.

---

## Chapter 4 — Method handlers: private wire, public extensions

Built-in MCP methods derive from private `WireMethodHandler`. Extension-defined
application methods derive from public `MethodHandler`. Both bases declare
method names, but they intentionally expose different callback boundaries.

A **method** is the string in the JSON-RPC request that says what operation the
client wants. Examples are `tools/list`, `tools/call`, `resources/read`, and
`subscriptions/listen`.

A **handler** is the C++ object that knows how to perform one family of methods.
For example, `ToolsHandler` knows the Tool methods, while `ResourcesHandler`
knows Resource methods.

No built-in handler is part of the embedder-facing API. Application code
registers Tools, Resources, Prompts, and Completion providers through
`MCPServer::registerObject`, which routes each object to the right private
handler. Discovery, subscriptions, and cancellation handlers are private too.

Public `MethodHandler` exists only for new extension method names. It receives
typed request metadata and serialized params instead of the internal parsed
wire DOM. Its helper methods send typed/serialized notifications, progress, and
logs without exposing `SubscriptionsHandler`.

The registry maps each method string to the shared handler object that owns it:

```text
"tools/list"           -> shared ToolsHandler
"tools/call"           -> shared ToolsHandler
"tasks/get"            -> shared ToolsHandler
"server/discover"      -> shared DiscoverHandler
"resources/read"       -> shared ResourcesHandler
"subscriptions/listen" -> shared SubscriptionsHandler
```

```mermaid
flowchart TD
    DISPATCH[MCPServer::handleRequest] --> BUILTINS[wire_method_handlers_]
    DISPATCH --> EXTENSIONS[extension_method_handlers_]
    BUILTINS -->|server/discover| DISCOVER[DiscoverHandler]
    BUILTINS -->|tools/list tools/call tasks/*| TOOLS[ToolsHandler]
    BUILTINS -->|resources/list resources/read templates/list| RES[ResourcesHandler]
    BUILTINS -->|prompts/list prompts/get| PROMPTS[PromptsHandler]
    BUILTINS -->|completion/complete| COMP[CompletionHandler]
    BUILTINS -->|subscriptions/listen| SUBS[SubscriptionsHandler]
    BUILTINS -->|notifications/cancelled| NOTIF[NotificationsHandler]
    EXTENSIONS --> CUSTOM[Application MethodHandler]
```

### Why a method registry?

The paired registries preserve one lookup flow while enforcing a safety
boundary: user-defined handlers cannot override built-in method names and
built-in parsed JSON does not leak into public callbacks.

Without the registry, `MCPServer::handleRequest()` would need a large chain of
`if method == ...` statements. The map keeps dispatch small and lets extensions
add methods without changing the central dispatcher.

### What public `handle()` receives

An extension handler implements:

```cpp
Result handle(const CppMcpServer::RequestContext &ctx,
              const std::string &params_jsonObj) override;
```

- Use typed `ctx` fields for identity, capabilities, log level, progress, and
  principal.
- Parse `params_jsonObj` with the application's JSON library only when
  needed. Protocol `_meta` has already been removed.
- Return a serialized JSON-object string for success.
- Return `CppMcp::JsonRpcError` for an explicit JSON-RPC error.

Private `WireMethodHandler` retains the internal
`bool handle(wireContext, request, response, result)` contract because built-in
methods must validate exact wire schemas.

### How the response envelope is finalized

Handlers return only the method result body. The dispatcher validates it,
finalizes the JSON-RPC response envelope, adds `resultType` when absent, and
stamps server metadata.

That means a handler can focus on this:

```json
{ "tools": [ ... ] }
```

and the dispatcher turns it into this JSON-RPC response shape:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "result": {
    "resultType": "complete",
    "tools": [ ... ]
  }
}
```

---

## Chapter 5 — The full request lifecycle

The following sequence is the core of the server architecture.

Read it from top to bottom as a pipeline. Each layer has a narrow job:

1. the transport receives bytes from the client;
2. wire helpers validate JSON-RPC shape;
3. authentication/authorization decide whether the caller may proceed;
4. `MCPServer` builds `WireRequestContext`, selects a handler, and converts a
   typed `RequestContext` for public extensions;
5. the handler calls application code;
6. the response is wrapped and sent back through the transport.

```mermaid
sequenceDiagram
    participant C as MCP Client
    participant T as Transport
    participant A as Auth / OAuth
    participant W as Wire helpers
    participant S as MCPServer
    participant H as WireMethodHandler
    participant E as public MethodHandler
    participant P as Primitive object

    C->>T: one JSON-RPC object
    T->>W: parse and transport preflight
    alt invalid JSON / batch array / bad HTTP headers
        W-->>T: JSON-RPC or HTTP error
        T-->>C: error response
    else valid single object
        opt authentication configured
            T->>A: authenticate(AuthContext)
            A-->>T: allow(principal, claims) or deny
        end
        T->>T: stamp trusted principal into internal _meta
        opt authorization configured
            T->>A: authorize(AuthContext, authentication)
            A-->>T: allow or deny
        end
        T->>T: rate-limit admission
        T->>S: handleRequest(request)
        S->>S: parse WireRequestContext
        S->>S: validate protocol version / id / method
        alt built-in MCP method
            S->>H: invoke private wire handler
            H->>P: execute tool / read resource / get prompt
            P-->>H: typed method result
            H-->>S: wire result or protocol error
        else extension method
            S->>E: handle(typed context, object-string params)
            E-->>S: object string or JsonRpcError
        end
        S->>W: finalize response envelope
        S-->>T: response or no-response
        T-->>C: JSON response or SSE response stream
    end
```

### Why validation is split

Transport-specific validation must happen before the request reaches
`MCPServer`:

- HTTP validates method/path/header constraints, `Accept`, origin policy, OAuth
  challenges, and SEP-2243 header/body agreement.
- stdio validates line-delimited JSON framing.
- both transports reject JSON-RPC batch arrays.

Transport-independent validation happens in `MCPServer`:

- JSON-RPC request id checks;
- `RequestContext` construction;
- protocol-version support;
- method lookup;
- response envelope finalization.

### Reading the lifecycle as failure points

Each early step can stop the request before application code runs:

| Stage | Example failure | Typical result |
|-------|-----------------|----------------|
| Parse/framing | Body is not valid JSON. | Parse or invalid-request error. |
| HTTP header validation | `Mcp-Method` says `tools/list` but body says `tools/call`. | `HeaderMismatch` (`-32020`). |
| Authentication | Bearer token is missing or invalid. | HTTP auth challenge or JSON-RPC error. |
| Authorization | Caller lacks required scope. | Authorization denial. |
| Request context | `_meta` protocol version is missing. | `Invalid params` (`-32602`). |
| Method dispatch | Method name has no registered handler. | `Method not found` (`-32601`). |

This layered failure model is intentional: cheap, generic checks happen before
expensive or application-specific work.

---

## Chapter 6 — Transport architecture

`Transport` is the server boundary between MCP wire framing and the
transport-independent dispatcher.

Before looking at the concrete classes, it helps to separate three ideas:

- **JSON-RPC is the message format.** MCP requests, responses, and notifications
  are JSON objects with fields such as `jsonrpc`, `id`, `method`, `params`,
  `result`, and `error`.
- **A transport is how those JSON objects move.** The same MCP JSON-RPC request
  can travel over stdio, HTTP, or a custom application transport.
- **The server dispatcher should not care which transport delivered the
  request.** Transports parse bytes, validate transport rules, authenticate the
  caller, and then hand one JSON object to `MCPServer::handleRequest()`.

In other words, the transport layer turns an external byte stream into one MCP
JSON-RPC object, and later turns the server's JSON-RPC response or notification
back into bytes for the client.

```mermaid
flowchart TD
    subgraph Common Transport Base
        BASE[Transport]
        AUTHCB[Authentication callback]
        AUTHZCB[Authorization callback]
        EXEC[Bounded ThreadPool]
        RL[Rate limiter admission]
    end

    subgraph Concrete Transports
        STDIO[StdioTransport]
        HTTP[PocoTransport]
    end

    STDIO --> BASE
    HTTP --> BASE
    HTTP --> SSE[SseStreamManager]
    BASE --> SERVER[MCPServer::handleRequest]
```

### Stdio transport

Stdio means **standard input / standard output**. It is the simplest local
process transport: one process launches another process, writes protocol
messages to the child process's stdin, and reads protocol messages from the
child process's stdout.

For MCP, stdio is useful when a desktop host or CLI tool starts a local MCP
server binary. There is no web server, port, URL, or HTTP header involved. The
framing rule is intentionally small: each line is one complete UTF-8 JSON-RPC
object.

```mermaid
sequenceDiagram
    participant Host as Host process
    participant Server as MCP server process

    Host->>Server: stdin line containing one JSON-RPC request
    Server->>Server: parse one JSON-RPC object
    Server-->>Host: stdout line containing one JSON-RPC response
```

`StdioTransport` therefore:

- reads one UTF-8 JSON object per input line;
- writes protocol JSON-RPC only to stdout;
- leaves stderr for diagnostics/logging;
- rejects batch arrays;
- stamps an empty trusted principal so client-supplied principal metadata cannot
  be spoofed;
- can route subscription/progress notifications by stream key.

### Streamable HTTP transport

HTTP means **Hypertext Transfer Protocol**. It is the request/response protocol
used by web clients and servers. A client opens a TCP connection, sends an HTTP
request with a method, path, headers, and optional body, and the server answers
with a status code, headers, and optional body.

For MCP Streamable HTTP, the body is a JSON-RPC object and the main HTTP method
is `POST`:

```http
POST / HTTP/1.1
Content-Type: application/json
Accept: application/json, text/event-stream
MCP-Protocol-Version: 2026-07-28
Mcp-Method: tools/list

{"jsonrpc":"2.0","id":"1","method":"tools/list","params":{"_meta":{...}}}
```

A normal HTTP response has one final body. That is enough for simple MCP calls:

```http
HTTP/1.1 200 OK
Content-Type: application/json

{"jsonrpc":"2.0","id":"1","result":{"resultType":"complete",...}}
```

Streamable HTTP adds one important capability: the response body may be an SSE
stream instead of a single JSON document. This implementation uses an SSE
response for `subscriptions/listen`, for requests carrying a progress token,
and for every HTTP `tools/call`. The last case lets a disconnected HTTP client
cancel the in-flight non-task Tool execution.

`PocoTransport` implements the Streamable HTTP server. It is POST-only for MCP
messages and:

- accepts single JSON-RPC objects in POST bodies;
- validates `Content-Type` and `Accept: application/json, text/event-stream`;
- validates SEP-2243 routing headers:
  - `MCP-Protocol-Version` must match `_meta` protocol version;
  - `Mcp-Method` must match the JSON-RPC method;
  - `Mcp-Name` must match the method target for `tools/call`,
    `resources/read`, `prompts/get`, `tasks/get`, `tasks/update`, and
    `tasks/cancel`;
  - supported `Mcp-Param-*` values must match the JSON body;
- returns `HeaderMismatch` (`-32020`) for header/body mismatch;
- serves OAuth protected-resource metadata when OAuth is enabled;
- uses request-scoped SSE when a request needs streamed notifications or a
  long-lived `subscriptions/listen` stream.

### What SSE is

SSE means **Server-Sent Events**. It is a way for an HTTP server to keep one HTTP
response open and write multiple event frames over time. The client still made a
normal HTTP request, but instead of receiving one response body and closing, it
keeps reading a stream.

An SSE response looks like this conceptually:

```http
HTTP/1.1 200 OK
Content-Type: text/event-stream

data: {"jsonrpc":"2.0","method":"notifications/progress",...}

data: {"jsonrpc":"2.0","id":"42","result":{"resultType":"complete"}}

```

Each `data:` line carries one JSON-RPC message serialized as text. Blank lines
separate events. The connection stays open until the server closes it or the
client disconnects. The server deliberately emits no SSE `id:` fields:
2026-07-28 does not provide transport resumability.

### Plain HTTP response vs SSE stream

| Response style | What the client receives | When `libCppMcp` uses it |
|----------------|--------------------------|---------------------------|
| JSON HTTP response | One JSON-RPC response object, then the HTTP response ends. | Simple requests such as `tools/list`, `resources/read`, or `server/discover` when no inline events are needed. |
| SSE HTTP response | One or more JSON-RPC messages over one open HTTP response. | Every `tools/call`, requests with a progress token, and `subscriptions/listen`. |

The important difference is not the request. Both start with an HTTP POST. The
difference is the response body:

- **plain JSON response**: one body, one final result;
- **SSE response**: a stream of frames, often notifications first and the final
  result later.

### How SSE is used by this server

A Streamable HTTP POST can become an SSE response stream for one of three
reasons:

1. **Progress stream** — a request carrying `_meta.progressToken` can emit
   progress or other inline notifications before its final response.
2. **Cancellable Tool stream** — every HTTP `tools/call` gets a request stream,
   even without a progress token, so disconnect closes the stream and routes
   cooperative cancellation to the live Tool call.
3. **Subscription stream** — `subscriptions/listen` keeps the POST open and uses
   the listen request id as the subscription id / stream key.

```mermaid
flowchart TD
    POST[HTTP POST with one JSON-RPC request] --> DECIDE{Needs streaming?}
    DECIDE -->|No| JSON[Return application/json response]
    DECIDE -->|Yes: progressToken| INLINE[Open request-scoped SSE stream]
    DECIDE -->|Yes: tools/call| TOOL[Open cancellable Tool SSE stream]
    DECIDE -->|Yes: subscriptions/listen| SUB[Open subscription SSE stream]
    INLINE --> FRAMES[Progress / notifications / final response frames]
    TOOL --> TOOLRESULT[Final response or disconnect cancellation]
    SUB --> ACK[Acknowledgement frame]
    SUB --> EVENTS[Future matching notification frames]
```

The stream key is how the server routes messages after the stream is open:

- for inline request streams, the stream key is the JSON-RPC request id;
- for subscription streams, the stream key is the `subscriptions/listen` request
  id;
- `SseStreamManager` maps that stream key to the open HTTP response sink;
- `Transport::sendMessage(stream_key, message)` serializes the message as an SSE
  frame and writes it to that sink.

---

## Chapter 7 — Authentication, authorization, and trusted principal flow

Authentication answers “who is calling?” Authorization answers “may that caller
do this?” The server supports both custom callbacks and built-in OAuth
protected-resource-server behavior.

These two checks are related but different:

- **Authentication** identifies the caller. Example: a bearer token validates and
  maps to principal `alice`.
- **Authorization** decides whether that caller may perform the requested action.
  Example: `alice` may list tools but may not call `delete_database`.

The server runs these checks before dispatch. This keeps application handlers
simple: when a Tool executes, the request has already passed the transport-level
security gates.

```mermaid
flowchart TD
    REQ[Inbound request] --> AUTHN{Authentication configured?}
    AUTHN -->|No| DEFAULT_ALLOW[Default allow]
    AUTHN -->|Yes| AUTHN_RUN[Run AuthHelper authentication]
    AUTHN_RUN -->|deny| DENY401[401 / JSON-RPC error]
    AUTHN_RUN -->|allow principal when available| STAMP[Transport stampPrincipal]
    DEFAULT_ALLOW --> STAMP
    STAMP --> AUTHZ{Authorization configured?}
    AUTHZ -->|No| DISPATCH[Dispatch]
    AUTHZ -->|Yes| AUTHZ_RUN[OAuth scopes + custom authz]
    AUTHZ_RUN -->|deny| DENY403[403 / JSON-RPC error]
    AUTHZ_RUN -->|allow| DISPATCH
    DISPATCH --> WCTX[WireRequestContext principal]
    WCTX --> TASKS[Task owner isolation]
    WCTX --> RATE[Principal rate buckets]
    WCTX --> RES[Resource/provider decisions]
```

### Why stamp a principal into `_meta`?

`MCPServer::handleRequest()` receives a JSON object from the transport. To keep
the dispatcher transport-agnostic while still carrying authenticated identity,
the transport writes the authenticated principal, when one is available, into a
server-internal `_meta` key before dispatch. HTTP OAuth/custom authentication can
populate a principal; unauthenticated stdio stamps an empty trusted principal.

Clients cannot assert this value. The transport overwrites any client-supplied
value, preventing principal spoofing.

The principal is internal server metadata, not a user-controlled request field.
That distinction matters because principal is used for security-sensitive
decisions such as task ownership and rate-limiter buckets.

```mermaid
flowchart LR
    TOKEN[Authorization header / local policy] --> AUTHN[Authentication]
    AUTHN --> PRINCIPAL[Trusted principal]
    PRINCIPAL --> STAMP[Internal _meta principal]
    STAMP --> WCTX[WireRequestContext]
    WCTX --> HANDLER[Built-in handler logic]
    WCTX --> CTX[Typed RequestContext for extensions]
```

### How handlers use the principal

Built-in handlers receive the principal in `WireRequestContext::principal`.
Public extension handlers receive the same trusted value in
`RequestContext::principal`. It is used for:

- task ownership and `tasks/get` / `tasks/update` / `tasks/cancel` isolation;
- principal-scoped rate-limiter buckets;
- application resource/provider authorization decisions;
- audit/logging context when applications choose to record it.

### OAuth in one paragraph

OAuth bearer-token deployments usually work like this: the client sends
`Authorization: Bearer <token>` on the HTTP request, the server validates that
token, extracts claims such as subject and scopes, maps the subject to a
principal, and then checks scopes against the requested MCP method and target.
`AuthHelper` owns that reusable OAuth logic; custom callbacks let applications
add local business rules.

---

## Chapter 8 — Tools, Resources, Prompts, and Completion

The built-in handlers adapt MCP method calls into application-owned primitives.

These four surfaces are the main way an MCP server becomes useful:

- **Tools** perform actions. They are like functions the model can ask the server
  to run.
- **Resources** provide context. They are like readable documents or data records
  addressed by URI.
- **Prompts** provide reusable prompt templates controlled by the user or host.
- **Completion** helps clients complete names, arguments, or references.

```mermaid
flowchart TD
    CLIENT[MCP client] --> SERVER[MCPServer]
    SERVER --> TOOLS[Tools: actions]
    SERVER --> RES[Resources: readable context]
    SERVER --> PROMPTS[Prompts: templates]
    SERVER --> COMP[Completion: suggestions]
```

### Tools

`ToolsHandler` implements:

- `tools/list` — serialize registered tool metadata;
- `tools/call` — validate arguments, create a neutral `InputContext`, execute
  the target `Tool`, and strictly serialize its typed result variant;
- `tasks/get`, `tasks/update`, `tasks/cancel` — task extension methods.

Tool execution can finish in three protocol ways:

| Result | Meaning |
|--------|---------|
| `resultType: "complete"` | Normal synchronous tool result. |
| `resultType: "input_required"` | MRTR request asking the client for sampling, elicitation, or roots input. |
| `resultType: "task"` | A task was created; the client should poll or subscribe for task state. |

Conceptually, the public Tool callback is a typed function:

```text
InputContext + serialized object-string arguments
    -> variant<CallToolResult, InputRequiredResult>
```

The Tool definition describes its name, input schema, optional output schema,
annotations, icons, and execution metadata. `ToolsHandler` handles the protocol
work around that function: listing tools, validating call params, invoking the
Tool object, converting typed results, enforcing outputSchema, and optionally
creating Tasks. It does not infer results from arbitrary JSON or repair invalid
content blocks.

### Resources

`ResourcesHandler` implements resource discovery and reads:

- `resources/list` for static and provider-backed resources;
- `resources/read` for content retrieval;
- `resources/templates/list` for URI templates;
- `notifications/resources/list_changed` and
  `notifications/resources/updated` fan-out through subscriptions.

Providers and templates can use the current request context to make
principal-aware decisions.

Resources are identified by URI. A static Resource may be as simple as
`file://guide.md` or `test://static/text`. A provider can generate a list of
resources dynamically, and a template describes URI patterns such as
`test://project/{name}`.

Use Resources when the client needs data to read. Use Tools when the client
needs the server to perform an action.

### Prompts

`PromptsHandler` implements:

- `prompts/list` for prompt metadata;
- `prompts/get` for rendering prompt messages.

Prompt handlers may also participate in MRTR-style flows if they need additional
client input.

A Prompt is a reusable recipe for messages. For example, a server might expose a
`summarize_bug` Prompt that accepts a bug id and returns a prepared set of
messages for the host to show the model.

### Completion

`CompletionHandler` implements `completion/complete` and delegates completions
to registered providers.

Completion is helper UX. It does not execute the main operation by itself; it
suggests possible values so a client can build a better request. For example, a
client might ask for completions while a user is typing a prompt argument or a
resource URI.

---

## Chapter 9 — Subscriptions and notifications

`subscriptions/listen` opens a long-lived filtered notification stream. A client
opens a subscription by making a normal JSON-RPC request whose id becomes the
stream key.

A **notification** is a JSON-RPC message with a `method` but no `id`. Because it
has no `id`, the receiver does not send a response. Notifications are useful for
events such as “the tool list changed” or “task status changed”.

A **subscription** is the client's statement of interest in future
notifications. The client tells the server which events it wants, and the server
sends only matching notifications to that subscription stream.

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server

    C->>S: subscriptions/listen id=sub-1 notifications={...}
    S-->>C: notifications/subscriptions/acknowledged
    S-->>C: later matching notification
    S-->>C: later matching notification
```

```json
{
  "jsonrpc": "2.0",
  "id": "sub-1",
  "method": "subscriptions/listen",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": { "name": "client", "version": "1" },
      "io.modelcontextprotocol/clientCapabilities": {
        "extensions": { "io.modelcontextprotocol/tasks": {} }
      }
    },
    "notifications": {
      "toolsListChanged": true,
      "resourcesListChanged": true,
      "resourceSubscriptions": ["test://resource"],
      "taskIds": ["task-abc"]
    }
  }
}
```

The first message on the stream is always an acknowledgement:

```json
{
  "jsonrpc": "2.0",
  "method": "notifications/subscriptions/acknowledged",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/subscriptionId": "sub-1"
    },
    "notifications": {
      "toolsListChanged": true,
      "resourcesListChanged": true,
      "resourceSubscriptions": ["test://resource"],
      "taskIds": ["task-abc"]
    }
  }
}
```

`notifications` is required and must be an object. Filter values are strictly
typed. `taskIds` additionally requires the tasks extension; missing capability
errors include `data.requiredCapabilities`.

The acknowledgement is queued before the subscription becomes visible to
broadcasts, so it is always the first message carrying this subscription id.
When the server tears a stream down gracefully, it sends the final
`subscriptions/listen` result with `resultType: "complete"`, server info, and
the same subscription id before closing the transport stream.

### Notification routing

```mermaid
flowchart TD
    LISTEN[subscriptions/listen] --> SUBREG[Subscription registry]
    SUBREG --> FILTERS[Filter: list changes, resource URIs, task ids]

    TOOLCHANGE[Tool registry changed] --> BROADCAST[broadcastNotification]
    RESCHANGE[Resource changed] --> BROADCAST
    PROMPTCHANGE[Prompt changed] --> BROADCAST
    TASKCHANGE[Task status changed] --> TASKNOTIFY[notifyTask]
    RESUPDATE[Resource updated] --> RESNOTIFY[notifyResourceUpdated]

    BROADCAST --> FILTERS
    TASKNOTIFY --> FILTERS
    RESNOTIFY --> FILTERS
    FILTERS --> SEND[sendNotification stream_key]
    SEND --> TRANSPORT[Transport::sendMessage]
```

### Why filters live in the handler

The transport knows only stream keys and wire framing. It should not know MCP
semantics such as “this subscriber asked for task X” or “this subscriber asked
for resource URI Y”. `SubscriptionsHandler` owns those filters and calls
`sendNotification()` only for matching stream keys.

### Common filters

| Filter | Meaning |
|--------|---------|
| `toolsListChanged` | Notify when the set of available Tools changes. |
| `resourcesListChanged` | Notify when the Resource list should be refreshed. |
| `promptsListChanged` | Notify when the Prompt list should be refreshed. |
| `resourceSubscriptions` | Notify when specific Resource URIs are updated. |
| `taskIds` | Notify when specific Tasks change status. |

The acknowledgement frame confirms that the server accepted the subscription and
registered the stream key. After that, matching events can arrive at any time
while the stream remains open.

---

## Chapter 10 — Progress and request-scoped notification streams

Progress is request-scoped. A client supplies `_meta.progressToken`; handlers
emit `notifications/progress` to the response stream keyed by the JSON-RPC
request id.

Progress is for long enough operations where the client should not stare at a
blank screen. A progress notification says “work is still happening” and may
include a numeric value, an optional total, and a human-readable message.

The progress token is chosen by the client. The server echoes that token in
`notifications/progress` so the client can connect the progress frame to the
original request.

```json
{
  "_meta": {
    "progressToken": "download-123",
    "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientInfo": { "name": "client", "version": "1" },
    "io.modelcontextprotocol/clientCapabilities": {}
  }
}
```

```mermaid
sequenceDiagram
    participant C as Client
    participant T as Transport
    participant S as MCPServer
    participant H as Handler/Tool

    C->>T: tools/call id=42 with _meta.progressToken=tok
    T->>S: handleRequest
    S->>H: handle(ctx.progress_token=tok in private wire context)
    H->>S: sendProgressNotification(stream_key=42, tok, 1)
    S->>T: sendMessage(42, notifications/progress)
    T-->>C: progress frame on request response stream
    H-->>S: final result
    S-->>T: JSON-RPC response for id=42
    T-->>C: final response frame/body
```

### How monotonic progress is enforced

`MCPServer` tracks the last value for an active request id + token pair and
suppresses stale or regressing progress values. This state exists only while
that ordinary request is in flight. Task-augmented execution does not use
`notifications/progress` or `notifications/message`; clients observe task
status through `tasks/get` or `notifications/tasks`.

For example, these values are accepted:

```text
1 -> 2 -> 3 -> 4
```

but this sequence suppresses the last value because progress decreased:

```text
1 -> 2 -> 3 -> 2
```

Progress is advisory. The final JSON-RPC response still determines whether the
operation completed, failed, requested input, or created a task.

---

## Chapter 11 — Tasks extension architecture

The tasks extension lets the server turn long-running tool work into a task
when the client declares `io.modelcontextprotocol/tasks` in request
capabilities.

A **task** is an explicit handle for work that continues after the initial
`tools/call` response. Instead of waiting for the whole operation inline, the
client receives a `taskId` and can check or subscribe to the task's status.

Use a task when work may take long enough that the client should regain control
quickly, such as indexing a repository, running a shell command, or calling a
slow external API.

Task states describe where the work is:

| Status | Meaning |
|--------|---------|
| `working` | The task is still running. |
| `input_required` | The task needs client-provided input before it can continue. |
| `completed` | The task finished and has a result. |
| `failed` | The task ended with an error or error result. |
| `cancelled` | Cancellation was requested and accepted. |

```mermaid
flowchart TD
    CALL[tools/call] --> CAPS{Client declared tasks extension?}
    CAPS -->|No| INLINE[Run tool inline]
    CAPS -->|Yes| CREATE[TaskManager::createToolTask]
    CREATE --> RETURN[Return CreateTaskResult resultType=task]
    CREATE --> WORKER[Worker executes tool]
    WORKER --> COMPLETE[completed + result]
    WORKER --> FAILED[failed + error/result]
    WORKER --> INPUT[input_required + inputRequests]
    INPUT --> UPDATE[tasks/update inputResponses]
    UPDATE --> WORKER
    COMPLETE --> GET[tasks/get DetailedTask]
    FAILED --> GET
    INPUT --> GET
    COMPLETE --> NOTIFY[notifications/tasks]
    FAILED --> NOTIFY
    INPUT --> NOTIFY
```

### Why tasks are principal-owned

`TaskManager` stores an `owner` string derived from the private wire context's
trusted principal.
Task operations must use the same owner to read, update, or cancel the task.
This prevents one authenticated caller from polling or cancelling another
caller's task.

### What each task method does

| Method | Behavior |
|--------|----------|
| `tools/call` | May return `CreateTaskResult` with `resultType: "task"`. |
| `tasks/get` | Returns `DetailedTask` with `resultType: "complete"`; includes result, error, or pending input requests. |
| `tasks/update` | Supplies `inputResponses` for an `input_required` task and acknowledges. |
| `tasks/cancel` | Requests cancellation and acknowledges. |
| `notifications/tasks` | Carries full `DetailedTask` state without `resultType`; notifications are not result objects. |

### How tasks and MRTR interact

If a task-running tool returns `input_required`, the task moves to
`input_required`. `TaskManager` exposes outstanding `inputRequests`, but keeps
continuation state internal. Clients send only `taskId` and `inputResponses` to
`tasks/update`. Unknown/already-answered keys are ignored; partial updates are
acknowledged and leave the task waiting. Responses for known canonical
sampling, elicitation, and roots requests are validated before task state is
changed; malformed responses fail with `Invalid params` and leave the request
outstanding. Once every outstanding key has a valid response, the task returns
to `working` and the worker receives the accumulated responses plus
server-owned continuation state. Input-request keys are never reused during one
task's lifetime.

The client can observe that flow in two ways:

1. call `tasks/get` repeatedly until the status is terminal; or
2. open `subscriptions/listen` with the task id and receive `notifications/tasks`
   whenever the task state changes.

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    participant T as TaskManager
    participant W as Worker

    C->>S: tools/call
    S->>T: create task
    S-->>C: resultType=task taskId=t1
    T->>W: run tool work
    W-->>T: completed / failed / input_required
    C->>S: tasks/get taskId=t1
    S-->>C: DetailedTask
```

---

## Chapter 12 — MRTR input-required results

MRTR lets a server-side operation ask the client for additional input without a
server-initiated request. For ordinary Tool/Prompt/Resource calls, the server
returns an `input_required` result with `inputRequests` and optional opaque
`requestState`; the client retries that original method with `inputResponses`
and the same `requestState`.

Task input is a separate persistent workflow. A task surfaces `inputRequests`
through `tasks/get` or `notifications/tasks`; the client answers with
`tasks/update.inputResponses_jsonObj`. Task continuation state never crosses the wire.

MRTR stands for **Multi Round-Trip Request**. It is useful when the server cannot
finish a request until the client supplies something only the client can provide:

- sampling: ask the client/model to produce a message;
- elicitation: ask the user for a value;
- roots: ask the client for allowed filesystem roots.

The server does not call back into the client with a separate JSON-RPC request.
Instead, the original result says “input is required,” and the client continues
the flow with the requested responses.

The two key fields are:

| Field | Purpose |
|-------|---------|
| `inputRequests` | The list/object describing what input the server needs. |
| `requestState` | Opaque state the server needs when the client continues. |

`requestState` should be treated as server-owned data. If an application encodes
authorization decisions or sensitive references in it, it should protect that
state from tampering.

```mermaid
sequenceDiagram
    participant Tool
    participant Server
    participant Client

    Tool-->>Server: input_required(inputRequests, requestState)
    Server-->>Client: resultType=input_required
    Client-->>Server: retry with inputResponses + requestState
    Server-->>Tool: execute with supplied inputResponses
    Tool-->>Server: complete result
    Server-->>Client: resultType=complete
```

### Capability gating

Before returning `input_required`, the server sanitizes requests against the
current request's capabilities:

- sampling requests require `clientCapabilities.sampling`;
- sampling-tool requests require `clientCapabilities.sampling.tools`;
- Form elicitation requires `supportsFormElicitation()`;
- URL elicitation requires `supportsUrlElicitation()`;
- roots requests require `clientCapabilities.roots_jsonObj`.

The key point is “current request”. The server does not remember that a client
declared sampling on a different request.

That means the same operation can be valid for one request and invalid for
another, depending on the `_meta.clientCapabilities` sent with that request.

---

## Chapter 13 — Rate limiting architecture

The server-owned `RateLimiter` runs before method dispatch. It is optional and
disabled by default.

Rate limiting protects the server from too much work in too little time. A
client may be buggy, a user may click repeatedly, or an external caller may send
bursts. The rate limiter decides whether a request is admitted before the
handler performs expensive work.

`libCppMcp` uses token buckets. A token bucket is a small counter that refills
over time:

- each admitted request spends one token;
- tokens refill at a configured rate;
- if the bucket is empty, the request is denied;
- burst capacity controls how many requests can arrive at once before denial.

```text
bucket capacity: 5 tokens
refill rate:     1 token / second
request cost:    1 token
```

```mermaid
flowchart LR
    REQ[Inbound request] --> KEY[Build rate key]
    KEY --> BUCKET[Token bucket]
    BUCKET -->|token available| DISPATCH[Dispatch]
    BUCKET -->|empty| DENY[JSON-RPC rate-limit error]

    PRINCIPAL[principal] --> KEY
    METHOD[method] --> KEY
    OBJECT[tool/resource/prompt target] --> KEY
    GLOBAL[global scope] --> KEY
```

### Why rate limiting is server-owned

Both stdio and HTTP should share the same rate-limit configuration and policy
logic. The transport gathers enough request data for an admission decision, then
delegates to the server-owned limiter through the base `Transport` API.

### What can be limited

Policies can be scoped by principal, method, method target, or globally. This is
important in the stateless model because the principal and target are stable
request attributes.

Examples:

| Scope | Example policy |
|-------|----------------|
| Global | Admit at most 100 requests per second process-wide. |
| Principal | Admit at most 10 `tools/call` requests per second per user. |
| Method | Limit `resources/read` more tightly than `tools/list`. |
| Object | Give a costly Tool a smaller bucket than a cheap Tool. |

Rate limiting happens at transport admission so both stdio and HTTP use the same
server-owned policy.

---

## Chapter 14 — Custom handlers and extension points

Applications usually register Tools, Resources, Prompts, and Completion
providers through `MCPServer::registerObject`. For protocol extensions, an
application can also register a custom `MethodHandler` through
`MCPServer::registerMethodHandler` — a separate entry point, because a custom
handler owns a new JSON-RPC method name rather than a single MCP object.

Most applications should start with Tools, Resources, and Prompts. A custom
`MethodHandler` is useful when you are implementing an extension method that is
not covered by those built-in surfaces.

The difference is:

| Need | Prefer |
|------|--------|
| The model should call an application function. | Tool |
| The model should read data by URI. | Resource / ResourceProvider |
| The host should list reusable prompt templates. | Prompt |
| You need a new JSON-RPC method name. | Custom `MethodHandler` |

Custom handlers participate in the same dispatch pipeline as built-in handlers:
transport validation, auth, rate limiting, request context parsing, callback
execution through `MethodHandler::handle()`, and response finalization.

```cpp
class MyExtensionHandler : public CppMcpServer::MethodHandler {
 public:
  MyExtensionHandler() : MethodHandler({"experimental/doThing"}) {}

  Result handle(const CppMcpServer::RequestContext &ctx,
                const std::string &params_jsonObj) override {
    (void)params_jsonObj;
    if (!ctx.hasScope("do-thing")) {
      return CppMcp::JsonRpcError{
          -32001, "The do-thing scope is required", std::nullopt};
    }
    // Escape with the application's chosen JSON library in real code.
    return R"({"accepted":true})";
  }
};

server.registerMethodHandler(std::make_shared<MyExtensionHandler>());
server.registerExperimentalCapability(
    "experimental/doThing", std::string("{}"));
```

### Rules for custom handlers

- Do not attempt to override built-in MCP methods; registration will fail.
- Treat `RequestContext` as the only source of client capabilities.
- Return a serialized JSON-object `std::string` for success or
  `CppMcp::JsonRpcError` for an explicit protocol error.
- Do not build a JSON-RPC envelope or return `_meta` with invalid/reserved keys.
  The server validates the object, supplies `resultType` when absent, and stamps
  server metadata.
- Use `sendNotification(stream_key, ...)` only with a request id or
  subscription id that is meaningful for the current flow.
- Advertise non-standard features through `capabilities.experimental_jsonObj`.

### Minimal custom handler checklist

When writing a handler, answer these questions first:

1. What exact method string will clients call?
2. What does `params` look like?
3. What successful `result` shape will you return?
4. Which client capability or extension is required, if any?
5. Should the method be rate-limited by method, principal, or object key?
6. Should it emit inline notifications or subscription notifications?

If the method needs long-running work, prefer returning a task rather than
blocking the request thread.

---

## Chapter 15 — Threading and ownership model

The server is designed so transports can keep reading while work runs.

Threading means multiple pieces of code may run at the same time. That matters
for an MCP server because one Tool might be slow while another client request is
arriving. The architecture separates I/O work, request dispatch, handler
registries, task state, and stream writing so each shared area can be protected
with the right mutex or worker queue.

Two simple rules guide the design:

- do not block the read loop on slow application work;
- do not let one thread mutate a registry while another thread iterates it
  without protection.

### Main ownership

```mermaid
flowchart TD
    SERVER[MCPServer] --> TRANSPORT[Transport]
    SERVER --> HANDLERS[Built-in handlers]
    SERVER --> AUTH[AuthHelper]
    SERVER --> RL[RateLimiter]
    SERVER --> PROGRESS[ProgressRegistry]
    TOOLS[ToolsHandler] --> TASKMGR[TaskManager]
    HTTP[PocoTransport] --> SSE[SseStreamManager]
```

### Threading rules

- Transport read loops own transport-specific I/O.
- Long-running transport request work runs on the bounded request pool so read
  loops are not blocked.
- Handler registries and server metadata are mutex-protected.
- Tools, Resources, and Prompts are accessed through snapshots where needed so
  registration changes do not invalidate active iteration.
- `TaskManager` protects task state with registry and per-task mutexes.
- `SseStreamManager` protects active stream sinks with its own mutex.
- `Transport::stop()` asks the derived transport to stop I/O and then drains
  admitted request workers. A concrete destructor must repeat that idempotent
  ordering before destroying state used by `sendMessage()` if callers can
  destroy the transport without first calling `stop()`.

### What owns what?

Ownership answers “who is responsible for destroying this object?”

- `MCPServer` owns the selected `Transport` and built-in handlers.
- Built-in handlers are private classes and store their registries/state
  directly. Public ABI-facing classes retain PIMPL.
- `ToolsHandler` owns `TaskManager` for task lifecycle state.
- `PocoTransport` owns `SseStreamManager` for HTTP SSE sinks.
- Application code owns the semantic behavior inside Tool/Resource/Prompt
  subclasses, while the handler binds those objects to the server runtime.

This ownership model keeps shutdown predictable: close or wake transport
streams, stop accepting new transport work, drain admitted request workers,
then destroy handlers and application primitives.

---

## Chapter 16 — Adding a new server feature safely

When adding or modifying server functionality, follow this checklist.

The safest way to add a feature is to decide which architectural layer owns it
before writing code. A bug often appears when logic is placed in the wrong
layer: for example, putting MCP method semantics in the HTTP transport, or
putting HTTP header validation inside a Tool.

Use this mental model:

```mermaid
flowchart TD
    QUESTION{What are you adding?}
    QUESTION -->|New domain action| TOOL[Tool]
    QUESTION -->|Readable data| RESOURCE[Resource / Provider]
    QUESTION -->|Prompt template| PROMPT[Prompt]
    QUESTION -->|New built-in MCP method| WIREHANDLER[WireMethodHandler]
    QUESTION -->|Extension method| HANDLER[MethodHandler]
    QUESTION -->|Wire shape| WIRE[McpWireProtocol]
    QUESTION -->|HTTP behavior| HTTP[PocoTransport]
    QUESTION -->|Long work| TASK[TaskManager]
```

### 1. Decide where the feature belongs

| Feature type | Where it usually belongs |
|--------------|--------------------------|
| New built-in MCP method | New or existing private `WireMethodHandler`. |
| New application extension method | Public `MethodHandler`. |
| Tool behavior | `Tool` subclass or `ToolsHandler`. |
| Resource behavior | `Resource`, `ResourceProvider`, `ResourceTemplate`, or `ResourcesHandler`. |
| Prompt behavior | `Prompt` or `PromptsHandler`. |
| Wire validation | `McpWireProtocol` or transport-specific code. |
| HTTP header/framing | `PocoTransport`. |
| stdio framing | `StdioTransport`. |
| Long-running operation state | `TaskManager` or handler-owned state keyed by request/task/principal. |

### 2. Keep the server stateless at protocol boundaries

Prefer explicit identifiers for cross-request work:

- current request id for in-flight request routing;
- subscription id for long-lived notification streams;
- task id plus principal for task state;
- application resource identifiers for application data;
- per-request `_meta` for client capabilities and protocol version.

This keeps behavior easy to reason about: every persistent thing has a visible
identifier and a clear owner.

### 3. Validate before user code runs

- Reject malformed JSON-RPC at the transport/wire boundary.
- Reject header/body mismatches before dispatch.
- Reject missing `_meta` or unsupported protocol versions in `MCPServer`.
- Reject missing capabilities before returning results that require those
  capabilities.

Validation should be as close as possible to the layer that understands the
rule. HTTP header rules belong in the HTTP transport. JSON-RPC envelope rules
belong in wire helpers and dispatch. Tool argument schema rules belong in the
Tool handler.

### 4. Preserve result shapes

Successful MCP responses should carry `resultType`:

- `complete` for normal results and ack results;
- `input_required` for MRTR;
- `task` for `CreateTaskResult`.

### 5. Route notifications by stream key

Use the stream key that matches the current flow:

- request id stream key for inline progress/custom notifications;
- subscription id stream key for `subscriptions/listen` notifications.

If a notification does not appear, first check the stream key. Most notification
delivery bugs are routing bugs: the notification was emitted, but not to a stream
that the transport currently has open.

---

## Chapter 17 — Debugging guide

Debugging an MCP server is easiest when you follow the same order as the request
lifecycle: transport, wire shape, request metadata, method dispatch, handler
logic, and finally notification routing.

Start by saving the exact JSON request and response. For HTTP, also save the
request headers. Most protocol issues become obvious when the body and headers
are compared side by side.

### A request returns `Invalid params` for missing metadata

Check that every non-`server/discover` request includes:

- `_meta.io.modelcontextprotocol/protocolVersion`;
- `_meta.io.modelcontextprotocol/clientInfo`;
- `_meta.io.modelcontextprotocol/clientCapabilities`.

For HTTP, also check that `MCP-Protocol-Version` matches the body.

Minimal valid metadata looks like:

```json
{
  "_meta": {
    "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientInfo": { "name": "client", "version": "1" },
    "io.modelcontextprotocol/clientCapabilities": {}
  }
}
```

### A request returns `HeaderMismatch` (`-32020`)

The HTTP SEP-2243 headers disagree with the JSON body. Check:

- `MCP-Protocol-Version` vs `_meta.io.modelcontextprotocol/protocolVersion`;
- `Mcp-Method` vs `method`;
- `Mcp-Name` vs `params.name` or `params.uri` for targeted methods;
- `Mcp-Param-*` values vs the corresponding JSON params.

### A request returns `UnsupportedProtocolVersion` (`-32022`)

The body advertised a protocol version not in `supportedVersions` from
`server/discover`. Use `2026-07-28` unless the library is updated to advertise a
newer version.

### A task cannot be read or cancelled

Tasks are isolated by authenticated principal. Verify the same principal is used
for `tools/call`, `tasks/get`, `tasks/update`, and `tasks/cancel`.

Also verify that the task id came from a `CreateTaskResult` and that the task has
not expired according to its TTL policy.

### A notification is not delivered

Check that:

- a `subscriptions/listen` stream is open;
- the listen request id is still active;
- the subscription filter includes the target list-change flag, resource URI, or
  task id;
- the transport still has an open stream for the stream key.

For inline notifications, also verify that the request opened a response stream.
For HTTP, that usually means the request carried a `progressToken` or was itself
`subscriptions/listen`.

---

## Chapter 18 — Source map

Use this map when navigating the server implementation.

When learning the codebase, start with the public header for the concept you are
studying, then read the implementation file. Public headers explain what an
embedder can rely on; implementation files show how the runtime does the work.

Recommended reading order for the server side:

1. `MCPServer.h` and `MCPServer.cpp` for lifecycle and dispatch;
2. `RequestContext.h` for per-request metadata;
3. `Transport.h`, `StdioTransport.cpp`, and `PocoTransport.cpp` for I/O;
4. one built-in handler such as `ToolsHandler.cpp`;
5. `SubscriptionsHandler.cpp`, `TaskManager.cpp`, and `SseStreamManager.cpp` for
   long-lived flows.

| Area | Key files |
|------|-----------|
| Server facade and dispatch | `libCppMcp/include/server/MCPServer.h`, `libCppMcp/src/server/MCPServer.cpp` |
| Per-request context | `libCppMcp/include/server/Handler/RequestContext.h` |
| Public extension-handler base | `libCppMcp/include/server/Handler/MethodHandler.h`, `libCppMcp/src/server/Handler/MethodHandler.cpp` |
| Private built-in handler base/context | `libCppMcp/private/server/Handler/WireMethodHandler.h`, `WireRequestContext.h`, and matching `.cpp` files |
| MCP objects (RpcBase family) | `libCppMcp/include/server/Rpc/` and `libCppMcp/src/server/Rpc/` (`RpcBase`, `Tool`, `Resource`, `ResourceProvider`, `ResourceTemplate`, `Prompt`, `CompletionProvider`) |
| Transport base | `libCppMcp/include/server/Transport/Transport.h`, `libCppMcp/src/server/Transport/Transport.cpp` |
| Stdio transport | `libCppMcp/src/server/Transport/StdioTransport.cpp` |
| Streamable HTTP transport | `libCppMcp/src/server/Transport/PocoTransport.cpp` |
| Wire helpers | `McpWireProtocol.cpp`, `McpWireContent.cpp`, `McpWireRequest.cpp`, and their shared private header |
| Tools and tasks methods | `ToolsHandler.cpp`, `ToolsTaskHandler.cpp`, `ToolsRegistry.cpp`, and `TaskManager.cpp` |
| Resources | `libCppMcp/private/server/Handler/ResourcesHandler.h`, `libCppMcp/src/server/Handler/ResourcesHandler.cpp` |
| Prompts | `libCppMcp/src/server/Handler/PromptsHandler.cpp` |
| Completion | `libCppMcp/src/server/Handler/CompletionHandler.cpp` |
| Subscriptions | `libCppMcp/private/server/Handler/SubscriptionsHandler.h`, `libCppMcp/src/server/Handler/SubscriptionsHandler.cpp` |
| SSE stream routing | `libCppMcp/private/server/Transport/SseStreamManager.h`, `libCppMcp/src/server/Transport/SseStreamManager.cpp` |
| Shared private helpers | `libCppMcp/private/common/MCPTransportDefines.h`, `libCppMcp/private/common/MCPHttpHeaders.h` |
| Server-private helpers | Declarations in `libCppMcp/private/server/`; implementations under matching `libCppMcp/src/server/` folders |
| Auth/OAuth | `libCppMcp/include/server/Transport/MCPOAuth.h`, `libCppMcp/private/server/Transport/MCPOAuthInternal.h`, `libCppMcp/src/server/Transport/MCPOAuth.cpp`, `libCppMcp/src/server/Transport/AuthHelper.cpp` |
| Rate limiting | `libCppMcp/include/server/RateLimitTypes.h`, `libCppMcp/include/server/RateLimiter.h`, `libCppMcp/src/server/RateLimiter.cpp` |

---

## Final mental model

Think of the server as five cooperating layers:

```mermaid
flowchart TD
    L1[Transport framing and auth]
    L2[Wire validation and principal stamping]
    L3[MCPServer stateless wire-context dispatch]
    L4[Private built-ins / typed public extensions]
    L5[Application primitives and task/subscription state]

    L1 --> L2 --> L3 --> L4 --> L5
    L5 -->|result / notification| L4
    L4 --> L3
    L3 --> L1
```

The architecture stays simple because the protocol boundary is stateless:

- discovery describes the server metadata and capabilities;
- each request declares protocol version and capabilities;
- transports authenticate each protected request independently;
- built-ins receive a fresh `WireRequestContext`; public extensions receive a
  fresh typed `RequestContext`;
- long-lived work is represented explicitly as tasks or subscriptions.

If you remember only one thing, remember this: transports move JSON-RPC messages,
`MCPServer` validates and dispatches them, handlers implement MCP surfaces, and
application primitives contain your product-specific behavior.
