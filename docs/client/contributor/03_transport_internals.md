# Client Transport Internals

The client transport boundary forwards one serialized JSON-RPC object through
HTTP or stdio I/O and delivers serialized inbound objects back to `MCPClient`.

This chapter covers the public base contract, message-handler PIMPL, HTTP POST
and SSE behavior, routing headers, stdio child processes, cancellation, and
restart requirements.

---

## 1. Base `Transport`

Public contract:

```cpp
virtual bool start() = 0;
virtual void stop() = 0;
virtual bool cancelRequest(const CppMcp::RequestId &request_id);
virtual SendResult sendMessage(std::string_view message_jsonObj) = 0;
```

Protected delivery:

```cpp
void dispatchMessage(
    std::string_view message_jsonObj,
    const std::optional<CppMcp::RequestId> &request_id = std::nullopt) const;
```

`setMessageHandler()` installs or detaches the client dispatcher. A transport
also returns `Transport::SendResult`, so the client learns whether a
synchronous response stream closed without checking a concrete transport type.
The optional typed `request_id` is transport context: HTTP supplies the id of
the POST whose response carried the message. It lets `MCPClient` fail the
correct request when an HTTP error body lacks a JSON-RPC id and reject a
mismatched response id.

Both `message_jsonObj` arguments are borrowed views. They remain valid only for
the duration of the call. A transport that queues an outbound message must copy
it; the client parses an inbound message synchronously before
`dispatchMessage()` returns.

```mermaid
flowchart LR
    IMPL["MCPClient::Impl"] -->|setMessageHandler| BASE["Transport"]
    CONCRETE["Poco/Stdio/Custom"] -->|dispatchMessage| BASE
    BASE -->|copied handler| IMPL
```

---

## 2. Handler PIMPL

`Transport::Impl` stores:

- mutable mutex;
- `MessageHandler`.

`setMessageHandler()` moves under lock.

`dispatchMessage()` copies under lock, releases lock, then invokes.

Why copy then invoke?

- derived transport does not hold handler mutex while arbitrary client routing
  runs;
- `MCPClient::stop()` can detach without deadlocking with handler code;
- handler replacement/detachment is thread-safe.

Do not add a separate handler field in concrete transports.

---

## 3. Streamable HTTP model

`PocoClientTransport` is stateless POST-only.

Each `sendMessage()`:

1. rejects if stopping;
2. copies/parses the serialized JSON only as needed for HTTP headers;
3. extracts request id key;
4. parses configured URI;
5. creates `HTTPClientSession`;
6. registers active session under lock;
7. builds POST and routing headers;
8. sends body;
9. receives response;
10. validates JSON or consumes SSE;
11. dispatches serialized message bytes;
12. RAII-removes session.

```mermaid
sequenceDiagram
    participant Pool
    participant HTTP as PocoClientTransport
    participant Session
    participant Server
    participant Client as MCPClient

    Pool->>HTTP: sendMessage(request)
    HTTP->>HTTP: register active session/id
    HTTP->>Session: send POST
    Session->>Server: headers + JSON body
    Server-->>Session: JSON or SSE
    Session-->>HTTP: response stream
    HTTP->>Client: dispatchMessage(serialized objects)
    HTTP->>HTTP: remove session
```

There is no standing GET SSE channel and no MCP session id.

---

## 4. HTTP routing headers

The transport mirrors body data into SEP-2243 headers.

### Protocol version

`messageProtocolVersion()` reads:

```text
params._meta.io.modelcontextprotocol/protocolVersion
```

and falls back to transport config.

It becomes:

```text
MCP-Protocol-Version
```

### Method

String method becomes encoded `Mcp-Method`.

### Routing name

`Mcp-Name` applies to object-addressed methods:

- `tools/call`: params.name;
- `prompts/get`: params.name;
- `resources/read`: params.uri;
- `tasks/get`: params.taskId;
- `tasks/update`: params.taskId;
- `tasks/cancel`: params.taskId.

Do not emit it for unrelated methods that happen to contain name/uri.

### Tool parameters

Tool input schemas may mark primitive paths with `x-mcp-header`.

After a successful `tools/list`, `MCPClient::handleResponse()` calls:

```cpp
transport->updateToolDefinitions(tools);
```

`HeaderSchemaCache` stores Tool name to header specs under mutex.

On `tools/call`, transport finds argument paths, converts JSON primitives to
header strings, encodes values, and writes `Mcp-Param-*`.

Contributor failure shield: changes to Tool list parsing can silently break
future HTTP Tool calls even though `tools/list` itself succeeds.

---

## 5. HTTP session tracking

State:

- `active_sessions_`: every current POST;
- `sessions_by_id_`: cancellable request id -> session;
- `session_mu_`: protects both;
- `stopping_`: blocks new registrations/sends.

The second stopping check occurs under session mutex to close the race:

```text
send checks false -> stop sets true -> send tries to register
```

Under-lock check rejects registration.

`SessionCleanup` removes the exact session and only erases id mapping when it
still points to that session.

This prevents an old cleanup from erasing a newer session mapping with the same
id key.

---

## 6. HTTP cancellation and stop

`cancelRequest(id)`:

1. converts id to canonical key;
2. records the id as cancelled under lock;
3. finds an already-registered session, if any;
4. aborts that session outside the lock;
5. returns true even when the send has not registered yet.

The pre-registration case matters. A queued HTTP request may be cancelled
before its worker reaches `sendMessage()`. The recorded id makes that later send
fail before network I/O. Returning true tells `MCPClient` not to post
`notifications/cancelled`: in MCP 2026-07-28, closing or suppressing the
request-scoped HTTP stream is the cancellation signal.

`stop()`:

1. sets stopping;
2. snapshots active sessions under lock;
3. aborts each outside lock.

Aborting outside lock avoids holding session mutex through POCO operations that
may block or reenter cleanup.

The worker receives `SendResult::Failed` after abort. Because
`MCPClient::stop()` clears request maps first, it cannot emit a competing
terminal event.

HTTP response bodies and individual SSE events are capped at the shared 10 MiB
MCP message limit. A declared or streamed response above the limit fails the
request instead of allowing an untrusted server to grow client memory without
bound.

---

## 7. SSE parser

`consumeSseBody()` reads lines while not stopping.

Recognized fields:

- `event:` event type;
- `data:` one or more data lines;
- `id:` ignored defensively because 2026-07-28 streams are not resumable;
- `:` comment/keepalive lines ignored because they contain no data;
- empty line ends event.

`dispatchSseEvent()`:

1. accepts empty or `message` event type;
2. joins data lines with newline;
3. validates JSON;
4. requires object;
5. calls `dispatchMessage` with the serialized event;
6. clears buffers.

At EOF it flushes buffered event because final response may omit trailing blank
line.

Do not dispatch JSON arrays. MCP framing expects one object.

---

## 8. HTTP timeout layers

The HTTP transport bounds connection establishment and writes. A
fire-and-forget notification also has a bounded wait for its HTTP
acknowledgement because it has no `RequestTracker` entry.

Id-bearing requests use the logical timeout owned by `MCPClient`. When that
deadline expires, the client removes the request and aborts its active HTTP
session. Do **not** add a fixed socket receive-idle timeout to these requests:
an acknowledged `subscriptions/listen` stream may be quiet indefinitely, and a
server is not required to send SSE keepalive comments.

For a subscription, the logical timeout applies only until
`notifications/subscriptions/acknowledged` transitions the tracker to
`Subscribed`. After that, the stream remains active until cancellation,
graceful completion, transport failure, or `stop()`.

The layers are therefore intentionally different:

- connect/send timeout: transport availability;
- notification receive timeout: fire-and-forget HTTP acknowledgement;
- request timeout: initial response, subscription acknowledgement, or MRTR
  input wait;
- no idle deadline after a subscription is acknowledged.

---

## 9. Stdio model

`StdioClientTransport` owns protocol framing and lifecycle state. A private
`CppMcp::ChildProcess` strategy launches a child with three pipes:

- client writes to child stdin;
- client reads MCP JSON from child stdout;
- client drains child stderr.

```mermaid
flowchart LR
    CLIENT -->|compact JSON + newline| STDIN["child stdin"]
    STDOUT["child stdout"] -->|one JSON object per line| CLIENT
    STDERR["child stderr"] --> DRAIN["drain only"]
```

Stderr is not a protocol channel. It may contain logs and must be drained to
avoid pipe backpressure.

Native strategies:

- POSIX desktop: `posix_spawn`, pipes, signals, and `waitpid`;
- Windows: `CreateProcessW`, inheritable Win32 pipes, and bounded process
  termination;
- AOSP API 24+: `fork`/`exec`, pipes, signals, and `waitpid`.

The transport itself contains no OS-specific process calls.

---

## 10. Stdio start

`start()`:

1. rejects empty command;
2. returns true when reader workers already represent an active run;
3. asks the native `ChildProcess` strategy to launch;
4. clears stopping;
5. starts stdout/stderr threads using named entry functions.

Every native strategy owns partial-launch cleanup.

---

## 11. Stdio send

`sendMessage()`:

1. checks not stopping and process strategy valid;
2. copies the serialized JSON and appends a newline;
3. locks `write_mu_`;
4. rechecks stopping;
5. writes the compact JSON plus newline through `ChildProcess::writeStdin`.

The second check closes the race with stop.

The native strategy handles interrupted or partial writes.

Never use formatted multi-line JSON over stdio.

---

## 12. Stdio read

`readLoop()`:

1. reads bounded chunks through `ChildProcess::readStdout`;
3. extracts newline-delimited messages;
4. discards an entire line if it exceeds 10 MiB;
5. strips CR/LF;
6. validates JSON;
7. dispatches the original serialized object only.

Stderr has a separate drain loop through `ChildProcess::readStderr`.

---

## 13. Stdio stop

`stop()`:

1. sets stopping;
2. serializes with concurrent writes;
3. invokes `ChildProcess::stop`, which closes child stdin and performs the
   native bounded termination/reap sequence;
5. joins stdout and stderr threads;
6. leaves the strategy ready for a fresh launch.

This is idempotent and enables later start.

Platform work must preserve:

- no zombie child;
- no double close;
- no blocked reader join;
- no old-run message after stop.

---

## 14. Custom transport review checklist

A custom transport implementation must:

- synchronize send and cancel state;
- support repeated start after stop;
- make stop idempotent;
- stop delivering before stop returns;
- accept handler detachment;
- deliver complete serialized JSON-RPC objects only;
- copy borrowed `string_view` values before retaining them;
- return `SendResult::Failed` on send failure and false on start failure;
- avoid blocking forever;
- implement cancellation honestly and return true only when it accepted native
  cancellation or recorded a pending cancellation;
- document transport-specific constraints.

Generation checks in MCPClient are backup, not substitute.

---

## 15. Transport tests

Client fixture exercises:

- stdio process launch and broad workflow;
- HTTP URL path and broad workflow;
- JSON response;
- request-scoped SSE progress;
- subscription SSE;
- HTTP cancellation;
- HTTP cancellation before POST-session registration;
- stdio cancellation fallback;
- stop with active request and subscription;
- restart;
- Tool header schema learning and later mirrored Tool call.

Server spec tests separately cover HTTP header correctness. If you change shared
`MCPHttpHeaders`, run both server spec and client suites.

---

## 16. Common mistakes

### Holding session mutex while aborting

Can block cleanup. Snapshot then abort outside.

### Forgetting EOF SSE flush

Drops final response without trailing blank event separator.

### Treating stderr as failure

Servers may log normally. Drain only.

### Closing native output handles before reader shutdown

Can race a blocked read. Let the native process strategy terminate the child,
then join both drain threads.

### Reusing HTTP transport state across built-in restart

Built-in transport is reconstructed by MCPClient. Keep per-transport caches
inside object.

### Adding protocol semantics to transport

Transport should not interpret Tool result meaning or MRTR beyond framing/header
needs.

---

Continue to [Request and Event Routing](04_request_event_routing.md).
