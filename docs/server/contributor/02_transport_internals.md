# Server Transport Internals in `libCppMcp`

## Beginner orientation — MCP, the spec, and transports

MCP messages are JSON-RPC objects, but they still need a way to move between a
client and server. That delivery layer is the transport. `libCppMcp` implements
stdio and Streamable HTTP transports for the MCP draft **2026-07-28** stateless
spec. The transport frames bytes, admits or rejects requests, and routes
responses/notifications without creating protocol sessions.

- **Why this document matters:** transport bugs can corrupt framing, leak auth
  assumptions, break SSE progress, or accidentally reintroduce sessions.
- **What this document covers:** the base `Transport`, `PocoTransport`,
  `StdioTransport`, SSE sinks, auth/rate-limit admission, threading, and
  shutdown.
- **How to use it:** use it whenever you change HTTP, stdio, SSE, auth admission,
  request threading, or transport tests.

This tutorial is for contributors who will modify the server transport layer in
`libCppMcp`. It explains the base `Transport` class, the Streamable HTTP
`PocoTransport`, the stdio `StdioTransport`, SSE stream routing, authentication
and authorization admission, rate limiting, threading, shutdown, and common
mistakes.

If you are new to this repository, first read
[Contributor internals](00_start_here_for_contributors.md) and
[Server architecture](01_server_architecture.md). This document zooms in on the
transport layer only.

---

## Chapter 1 — What a transport is responsible for

A transport moves JSON-RPC messages between a client and `MCPServer`. It is the
boundary between bytes and server dispatch.

The transport is responsible for:

- reading bytes from stdio or HTTP;
- framing those bytes into exactly one JSON-RPC object per request;
- rejecting JSON-RPC batches;
- applying transport-level HTTP rules such as method, content type, accept
  headers, origin policy, and request size limits;
- validating Streamable HTTP routing headers;
- running authentication and authorization callbacks;
- stamping the trusted principal into internal `_meta`;
- applying the server-owned rate limiter before expensive dispatch;
- choosing whether the response is a single JSON object or an SSE stream;
- delivering server-emitted messages to stdout or SSE sinks;
- shutting down only after in-flight request workers are drained.

The transport is **not** responsible for Tool, Resource, Prompt, Completion, or
Task semantics. Those belong to `MCPServer`, private `WireMethodHandler`
subclasses, and the application objects they invoke.

```mermaid
flowchart LR
    CLIENT[MCP client] --> BYTES[Bytes / HTTP request]
    BYTES --> TRANSPORT[Transport]
    TRANSPORT --> ADMIT[Parse, auth, rate-limit admission]
    ADMIT --> SERVER[MCPServer message handler]
    SERVER --> BUILTIN[private WireMethodHandler]
    SERVER --> EXTENSION[public extension MethodHandler]
    BUILTIN --> RESULT[JSON-RPC result/error]
    EXTENSION --> RESULT
    RESULT --> TRANSPORT
    TRANSPORT --> CLIENT
```

---

## Chapter 2 — Key files

| File | Purpose |
| --- | --- |
| `libCppMcp/include/server/Transport/Transport.h` | Public abstract base class and shared transport APIs. |
| `libCppMcp/src/server/Transport/Transport.cpp` | Base implementation: immutable runtime binding, shared admission, bounded asynchronous dispatch, and exception mapping. |
| `libCppMcp/private/server/Transport/PocoTransport.h` | Private Streamable HTTP transport declaration. |
| `libCppMcp/src/server/Transport/PocoTransport.cpp` | Streamable HTTP implementation using POCO Net. |
| `libCppMcp/private/server/Transport/StdioTransport.h` | Private stdio transport declaration. |
| `libCppMcp/src/server/Transport/StdioTransport.cpp` | Stdio implementation. |
| `libCppMcp/private/server/Transport/SseStreamManager.h` | SSE sink registry and message routing. |
| `libCppMcp/src/server/Transport/SseStreamManager.cpp` | SSE event formatting, sink registration, routing, and shutdown. |
| `libCppMcp/private/common/ThreadPool.h` | Bounded worker pool used for transport requests, Tool tasks, and client work. |
| `libCppMcp/private/common/Platform/StdinReader.h` | Timeout-bounded native stdin strategy. |
| `libCppMcp/src/common/Platform/StdinReader*.cpp` | POSIX/AOSP and Windows stdin implementations. |
| `libCppMcp/private/common/Platform/SecureRandom.h` | Native secure randomness contract used by Tasks and crypto. |
| `libCppMcp/private/server/Transport/McpWireProtocol.h` | JSON-RPC/MCP wire-shape helpers used by transports. |
| `libCppMcp/private/server/Transport/OriginPolicy.h` | HTTP Origin allow policy. |
| `libCppMcp/private/server/Transport/ProtocolVersionPolicy.h` | Protocol-version normalization used by HTTP header checks. |
| `libCppMcp/private/common/MCPTransportDefines.h` | Transport-only constants, MIME strings, HTTP header names, and size limits. |
| `libCppMcp/private/common/MCPHttpHeaders.h` | SEP-2243 routing/header encoding and `Mcp-Param-*` schema helpers shared by HTTP client/server code. |

The concrete transport classes are private implementation details. Embedders
select them through the `ServerCreateInfo` transport fields
(`transportKind`/`port`/`customTransport`), not by constructing `PocoTransport`
or `StdioTransport` directly.

---

## Chapter 3 — The base `Transport` contract

`Transport` is an abstract base class with two operations every concrete
transport must implement:

```cpp
virtual bool sendMessage(std::string_view stream_key,
                         std::string_view message_jsonObj) = 0;

virtual void start() = 0;
```

`sendMessage()` returns whether the concrete transport accepted the message.
For HTTP, `false` commonly means the named SSE stream no longer exists. For
stdio, it means stdout could not accept the complete JSON-RPC line.
Both views are valid only until the call returns. A transport that queues a
message or stream key must copy it.

The base implementation stores one `Transport::Binding` behind
`Transport::Impl`. The binding contains:

- the transport-independent `MessageHandler`;
- authentication and authorization policies;
- the private `ServerRuntime` interface used for rate limiting, Tool schema
  lookup, and stream-close notification;
- protected-resource metadata and its configured URL.

`MCPServer` installs the binding once. `Transport::unbind()` clears it before
server-owned handlers are destroyed, which is essential when an application
keeps a custom `Transport` alive longer than its `MCPServer`.

Concrete transports invoke the bound message handler after shared admission.
It borrows one complete serialized request and returns an owned serialized
response or `std::nullopt` for a notification/no-immediate-response path. The
base class also provides `executeRequestAsync(serialized_request)`, which takes
ownership of the request string and submits it to the bounded request pool. The
worker calls the handler and routes any returned response through
`sendMessage(stream_key, response)`. The method returns `false` if shutdown has
already stopped queue admission.

---

## Chapter 4 — Stream keys

The stateless protocol does not use sessions. Instead, server-to-client delivery
uses explicit stream keys.

| Delivery target | Stream key |
| --- | --- |
| Inline response-stream messages for one request | JSON-RPC request id |
| `subscriptions/listen` notification stream | subscription id / listen request id |
| Stdio output | ignored because stdout is one shared stream |

The base asynchronous worker derives the stream key from the JSON-RPC request
id. If the handler returns a response, it calls
`sendMessage(stream_key, response)`. For HTTP, that routes to an SSE sink. For
stdio, it writes a newline-delimited JSON object to stdout.

---

## Chapter 5 — Authentication, authorization, and principal stamping

The transport boundary owns auth admission because it has access to transport
metadata such as HTTP headers, remote address, body size, method, URI, and raw
payload.

The server installs one `Transport::Binding` containing the request handler,
authentication/authorization policies, private runtime interface, and
protected-resource metadata.

Concrete transports build an `AuthContext` and call:

```cpp
AuthenticationResult authentication = authenticate(context);
AuthorizationResult authz = authorize(context, authentication);
```

After successful authentication, the transport stamps the authenticated
principal into a server-internal `_meta` key using `McpWireProtocol` helpers.
This overwrites any client-supplied value for that key, which prevents principal
spoofing.

Important rule for contributors:

> Never trust identity from normal request params. If server internals need the
> caller identity, use the principal stamped by the transport and parsed into
> `RequestContext`.

---

## Chapter 6 — Rate limiting at the transport boundary

`Transport::checkRateLimitAdmission(...)` applies the server-owned rate limiter
before dispatch. It builds a `RateLimitRequest` with:

- transport name (`"stdio"` or `"http"`);
- JSON-RPC method;
- object key from method params, such as tool name or resource URI;
- notification flag;
- trusted principal from stamped `_meta`.

If rate limiting denies a request with a JSON-RPC id, the helper builds a
JSON-RPC error response. If the denied item is a notification, there is no
response body.

`notifications/cancelled` bypasses rate limiting so cancellation can still stop
work during load.

---

## Chapter 7 — Request threading and shutdown

`Transport::Impl` owns asynchronous request lifecycle. It runs work on a
bounded `ThreadPool` (fixed worker threads draining a queue) rather than
spawning one thread per request, so thread count stays capped regardless of
request volume. `ToolsHandler` owns a separate pool for task-augmented Tool
executions.

It provides:

- `executeRequestAsync(req)`: queues the request unless shutdown has begun;
- bounded pending-task admission; saturation returns false so the transport can
  fail the request instead of growing memory without limit;
- `shutdownAndWait()`: stops new submissions, drains every queued/running task,
  and joins the fixed workers. Concurrent callers all wait for the same drain.

The nonvirtual public `Transport::stop()` template first rejects calls from one
of its own request workers, then invokes the concrete `requestStop()` I/O hook,
and finally drains the worker pool. A concrete destructor must repeat that
idempotent ordering before destroying state used by `sendMessage()` if callers
can destroy the transport without first calling `stop()`. Both built-in
destructors provide that safety net.

This is especially important for `PocoTransport`: request workers can emit SSE
messages. The SSE manager is shut down first (waking any blocked
`subscriptions/listen` handlers) and only then is the HTTP server stopped, so
teardown does not stall waiting on a keepalive interval.

---

## Chapter 8 — `PocoTransport` overview

`PocoTransport` implements MCP Streamable HTTP using POCO Net. It is selected by
constructing `MCPServer` with:

```cpp
CppMcpServer::ServerCreateInfo info;
info.implementation.name = "example";
info.implementation.version = "1.0";
info.transportKind = CppMcp::TransportKind::StreamableHttp;
info.port = 8080;
CppMcpServer::MCPServer server(std::move(info));
```

The transport listens on `127.0.0.1:<port>` and serves:

- `POST /`
- `POST /mcp`
- `OPTIONS /` and `OPTIONS /mcp` for CORS preflight
- `GET /.well-known/oauth-protected-resource` when OAuth metadata is configured
- `GET /.well-known/oauth-protected-resource/mcp` for the `/mcp` sub-path form

It intentionally does **not** implement old session endpoints, DELETE session
termination, or GET SSE polling. Every POST contains exactly one JSON-RPC
object.

---

## Chapter 9 — `PocoTransport` HTTP admission order

`PocoTransport::handleHttpRequest()` follows a strict order. Preserve this order
unless you have a very specific reason to change it.

1. Set CORS headers.
2. Validate Origin with `OriginPolicy`.
3. Normalize the path and serve protected-resource metadata if requested.
4. Reject paths other than `/` and `/mcp`.
5. Handle `OPTIONS`.
6. Require `POST` for MCP messages.
7. Require `Accept` to allow both `application/json` and
   `text/event-stream`.
8. Require `Content-Type: application/json`.
9. Enforce maximum header size.
10. Enforce maximum body size from `Content-Length` and while reading.
11. Parse JSON.
12. Reject arrays and non-objects.
13. Validate that a message handler is installed.
14. Validate SEP-2243 routing headers.
15. Authenticate.
16. Stamp authenticated principal.
17. Preflight JSON-RPC shape.
18. Authorize.
19. Rate-limit.
20. Dispatch no-response notifications or normal requests.
21. Choose JSON response vs SSE stream.

Early failures generally return HTTP error statuses. JSON-RPC-level failures use
JSON-RPC error objects when the request shape has enough information to do so.

```mermaid
flowchart TD
    POST[HTTP request] --> ORIGIN[Origin policy]
    ORIGIN --> ROUTE[Path / method / Accept / Content-Type]
    ROUTE --> SIZE[Header and body size limits]
    SIZE --> PARSE[Parse JSON object]
    PARSE --> HEADERS[Validate SEP-2243 headers]
    HEADERS --> AUTHN[Authenticate]
    AUTHN --> STAMP[Stamp trusted principal]
    STAMP --> PREFLIGHT[JSON-RPC preflight]
    PREFLIGHT --> AUTHZ[Authorize]
    AUTHZ --> LIMIT[Rate limit]
    LIMIT --> MODE{Response mode}
    MODE -->|Notification| ACCEPT[HTTP 202]
    MODE -->|Normal request| JSON[HTTP 200 JSON]
    MODE -->|Tool/progress/listen| SSE[HTTP 200 SSE]
```

---

## Chapter 10 — SEP-2243 routing headers in `PocoTransport`

Streamable HTTP requests can include routing headers:

- `MCP-Protocol-Version`
- `Mcp-Method`
- `Mcp-Name`

`PocoTransport` checks these against the JSON body:

- `MCP-Protocol-Version` must normalize to a supported version and match
  `_meta.io.modelcontextprotocol/protocolVersion` when both are present.
- `Mcp-Method` must match the JSON-RPC `method`.
- `Mcp-Name` must match the request target:
  - `params.name` for `tools/call`;
  - `params.name` for `prompts/get`;
  - `params.uri` for `resources/read`;
  - `params.taskId` for `tasks/get`, `tasks/update`, and `tasks/cancel`.

Header values may use the SEP-2243 sentinel `=?base64?<standard-base64>?=` for
non-ASCII or whitespace-bearing values. The sentinel body is **standard** base64
(RFC 4648 §4, `+`/`/`, `=` padding) — not base64url. `decode_routing_header()`
handles the wrapper and tolerates intermediaries (including POCO's own header
parser) that strip the literal `=` characters, re-padding as needed before
decoding.

Header mismatch returns JSON-RPC `HeaderMismatch` (`-32020`) with HTTP 400.

---

## Chapter 11 — `PocoTransport` response modes

After admission, the transport chooses one of three response modes.

### No-response notification

Notifications have no JSON-RPC id. The transport invokes the message handler
synchronously and returns HTTP 202 Accepted.

### Single JSON response

Most ordinary requests return one JSON object with `Content-Type:
application/json`.

Ordinary requests that are not Tool calls and have no progress token use this
mode. A handler that tries to send an inline message when no stream exists gets
`false` from `sendMessage()`.

### SSE stream response

An SSE response is opened when:

- the method is `subscriptions/listen`; or
- the request has a progress token; or
- the method is `tools/call`.

The SSE stream key is the JSON-RPC request id. Inline progress/notifications and
the final result are written to the same stream. Every HTTP `tools/call` uses a
stream so an early client disconnect invokes stream-close cancellation for an
in-flight ordinary Tool call. A task-augmented Tool returns its task handle
immediately and does not emit progress or log notifications while its task runs.
For `subscriptions/listen`, the stream stays open until shutdown or disconnect.

---

## Chapter 12 — SSE stream manager

`SseStreamManager` maps stream keys to sinks. A sink contains:

- mutex and condition variable;
- output stream pointer;
- stream key;
- no SSE event id (the stateless protocol has no resumability);
- closed flag.

For a normal request stream, `PocoTransport` sends the SSE headers and registers
the sink before queueing asynchronous dispatch. For a subscription it first
registers a pending sink, validates/dispatches the listen request, and commits
the HTTP 200 SSE response only when validation succeeds. This preserves a normal
HTTP error response for invalid subscriptions and acknowledgement-first order
for valid ones.

`sendMessage(stream_key, message)` validates the serialized message privately
and calls `sse_->routeMessage(stream_key, message)`. A message carrying a
JSON-RPC `id` is the final response, so the manager closes that request stream
after writing it.
Frames contain only `data: <compact-json>` followed by a blank line. They never
contain an SSE `id:` field because resumability is not part of 2026-07-28.

If no sink exists for a key, the message is dropped and logged. This can happen
when the client did not request progress/SSE or when the stream is already
closed.

SSE frames are transport-level frames. The data payload is still a compact
JSON-RPC message.

---

## Chapter 13 — `PocoTransport` shutdown

`Transport::stop()` invokes `PocoTransport::requestStop()`, then drains request
workers:

1. sets `stopping_`;
2. shuts down all SSE sinks to wake blocked HTTP handlers;
3. stops and releases the POCO server;
4. notifies `server_cv_` so `start()` can unblock;
5. the base stop template calls `shutdownAndWait()` to drain request workers.

The order matters. Active HTTP request handlers can be blocked waiting on SSE
sinks, and worker threads can call `sendMessage()`. Do not free shared state
while those threads can still touch it.

---

## Chapter 14 — `StdioTransport` overview

`StdioTransport` implements MCP stdio transport. It is the default transport
(no `transportKind` set on the create-info):

```cpp
CppMcpServer::ServerCreateInfo info;
info.implementation.name = "example";
info.implementation.version = "1.0";
CppMcpServer::MCPServer server(std::move(info));
```

It reads newline-delimited JSON-RPC messages from stdin and writes
newline-delimited JSON-RPC messages to stdout.

Important stdio rules:

- stdout is reserved exclusively for valid MCP messages;
- diagnostics must go to stderr through the server logger;
- generic transport diagnostics must not claim an application identity or
  include protocol payloads/application exception text;
- each message is one line;
- messages must not contain embedded newlines;
- there is no stream multiplexing, so `stream_key` is ignored on output;
- batches are rejected.

---

## Chapter 15 — `StdioTransport` read loop

`StdioTransport::start()` emits one generic transport startup event through the
server logger, then enters a timeout-bounded read loop through the private
`CppMcp::StdinReader` strategy. The transport never claims an application or
example identity. It does not install process-global signal handlers; embedders
own signal policy and call `MCPServer::stop()` from a safe control thread.

Native strategies use `poll`/`read` on POSIX/AOSP and Win32 input handles on
Windows. The transport owns one platform-neutral `stdin_buffer_`, avoiding any
poll/iostream buffering split.

The loop:

1. processes all complete newline-delimited messages already in the buffer;
2. handles EOF by processing a final unterminated message if present;
3. caps unterminated buffer size;
4. asks `StdinReader` for a timeout-bounded chunk;
5. appends data chunks to `stdin_buffer_`.

When the loop exits, `shutdownAndWait()` joins in-flight request workers before
the server tears down handlers.

---

## Chapter 16 — `StdioTransport` message processing

`processStdinLine()` handles one complete line:

1. Ignore empty lines.
2. Enforce maximum message size.
3. Parse JSON; parse errors return JSON-RPC parse error with id null.
4. Stamp an empty unauthenticated principal, overwriting any spoofed principal.
5. Reject JSON-RPC batch arrays.
6. Build the stream key from the JSON-RPC id.
7. Authenticate if a callback is configured.
8. Preflight JSON-RPC shape.
9. Authorize if a callback is configured.
10. Rate-limit.
11. Dispatch no-response notifications synchronously.
12. Dispatch normal requests asynchronously.

Notifications are processed synchronously so state updates such as cancellation
cannot race behind later requests. Normal requests run asynchronously so a slow
Tool does not block stdin reading.

```mermaid
flowchart TD
    LINE[stdin line] --> PARSE[Parse JSON]
    PARSE --> STAMP[Stamp anonymous/trusted principal]
    STAMP --> BATCH[Reject batches]
    BATCH --> AUTHN[Authenticate callback]
    AUTHN --> PREFLIGHT[JSON-RPC preflight]
    PREFLIGHT --> AUTHZ[Authorize callback]
    AUTHZ --> LIMIT[Rate limit]
    LIMIT --> KIND{Notification?}
    KIND -->|yes| SYNC[Dispatch synchronously]
    KIND -->|no| ASYNC[executeRequestAsync]
    SYNC --> DONE[No stdout response]
    ASYNC --> STDOUT[Response/progress written to stdout]
```

---

## Chapter 17 — `StdioTransport` writes

`sendMessage()` writes the already serialized JSON message to stdout followed
by a newline.

Writes are protected by `cout_mutex_` because multiple worker threads can emit
responses, progress, or notifications concurrently. Without the mutex, two JSON
messages could interleave on stdout and corrupt the MCP stream.

The `stream_key` parameter is ignored for stdio. It still appears in the method
signature because HTTP needs it for SSE routing and the base transport API is
shared.

---

## Chapter 18 — Comparing HTTP and stdio

| Concern | `PocoTransport` | `StdioTransport` |
| --- | --- | --- |
| Input framing | One HTTP POST body | One newline-delimited stdin line |
| Output | JSON response or SSE stream | One stdout line per JSON-RPC message |
| Stream key | Request id or subscription id maps to SSE sink | Ignored; stdout is single stream |
| Origin checks | Yes | No HTTP origin |
| Routing headers | SEP-2243 headers validated | Not applicable |
| Auth context | HTTP method, URI, path, headers, remote address, body, payload | body size and payload |
| OAuth metadata route | Yes | No |
| No-response notifications | HTTP 202 | No stdout response |
| Progress | Requires a progress token; response is SSE | Written as separate stdout messages |
| Ordinary `tools/call` | SSE so disconnect can cancel live work | Normal asynchronous stdout response |
| Subscription stream | Long-lived SSE response | Notifications share stdout |
| Shutdown | Stop POCO, close SSE, drain workers | Stop read loop, drain workers |

---

## Chapter 19 — Adding a new transport

To add a new server transport:

1. Subclass `CppMcpServer::Transport`.
2. Implement `start()`.
3. Implement thread-safe `sendMessage(stream_key, message)`.
4. Override protected `requestStop()` when `start()` blocks on transport I/O;
   make it idempotently unblock that event loop.
5. Frame exactly one complete serialized JSON-RPC message at a time.
6. Call `admitRequest(transport_name, message, auth_context_factory)`.
7. On `Reject`, render the optional owned serialized `denial`.
8. On `DispatchNoResponse`, call `messageHandler()` synchronously when ordering
   matters.
9. On `DispatchExpectResponse`, move/copy the owned admitted request into
   `executeRequestAsync()`.
10. Build `AuthContext` from the borrowed serialized payload plus
    transport-specific metadata. Copy fields only if retained.
11. Let the base admission helper parse JSON, reject arrays/malformed messages,
    authenticate, stamp principal/scopes, preflight, authorize, and rate-limit.
12. Let the nonvirtual public `stop()` template call `requestStop()` and drain
    workers; do not reimplement the drain sequence.
13. Add `CppMcp::TransportKind` wiring if this is a built-in transport.
14. Add integration tests for success, parse failure, batch rejection, auth
    denial, rate-limit denial, and shutdown behavior.

`admitRequest()` borrows the inbound `string_view` only until it returns.
`AdmitOutcome::request_jsonObj` and `denial_jsonObj` are owned strings, so they
remain valid after the input buffer is reused. The bound message handler also
borrows its request object string for the call and returns an owned object
string.

---

## Chapter 20 — Common transport bugs

### Bug: writing non-MCP text to stdout

For stdio, stdout must contain only valid MCP JSON-RPC messages. Logs must go to
stderr.

### Bug: freeing streams before worker shutdown

Worker threads can call `sendMessage()`. Stop/wake the transport I/O first,
drain workers, and only then destroy resources used by `sendMessage()`.

### Bug: trusting client-supplied principal metadata

Always stamp the principal after authentication. Never preserve a principal key
sent by the client.

### Bug: selecting the wrong HTTP response mode

HTTP progress requires a progress token, subscriptions require a long-lived SSE
stream, and every `tools/call` requires a request SSE stream for disconnect
cancellation. Other requests should stay on the simpler JSON response path
unless they carry a progress token.

### Bug: treating discovery as a session

The transport must not create protocol session state for `server/discover`.
Every request remains self-contained.

### Bug: dispatching notifications asynchronously when ordering matters

Cancellation and other no-response notifications should take effect before later
requests race ahead.

---

## Chapter 21 — Tests to run after transport changes

Run from the repository root:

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

For HTTP-specific changes, make sure tests cover both JSON responses and SSE
responses. For stdio-specific changes, make sure stdout remains valid JSON-RPC
only and that long-running requests do not block reading subsequent lines.

---

## Chapter 22 — Specification references

Pinned MCP 2026-07-28 transport docs:

- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/transports/index.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/transports/stdio.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/transports/streamable-http.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/patterns/progress.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/patterns/subscriptions.mdx`
- `~/develop/modelcontextprotocol/docs/specification/2026-07-28/basic/authorization/index.mdx`

Relevant SEPs:

- `~/develop/modelcontextprotocol/docs/seps/2243-http-standardization.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2567-sessionless-mcp.mdx`
- `~/develop/modelcontextprotocol/docs/seps/2575-stateless-mcp.mdx`

External references:

- [POCO Net documentation](https://docs.pocoproject.org/current/Poco.Net.html)
- [Server-Sent Events](https://html.spec.whatwg.org/multipage/server-sent-events.html)
- [JSON-RPC 2.0 Specification](https://www.jsonrpc.org/specification)
- [Model Context Protocol](https://modelcontextprotocol.io/)
