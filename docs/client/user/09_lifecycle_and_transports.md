# Chapter 09 — Lifecycle and Transports

This chapter explains what happens when an `MCPClient` starts and stops, how a
fresh restart works, and how to choose or implement a transport.

Lifecycle is not just cleanup. It defines which callbacks may still run, which
handles remain valid, and whether old network work can affect a new run.

---

## 1. The client starts stopped

Constructing the object stores immutable configuration. It does not open a
network connection or launch a child process.

```cpp
CppMcpClient::MCPClient client(std::move(info));

CppMcpClient::RequestHandle handle = client.listTools();
// handle == 0 because start() has not been called.
```

The lifecycle is:

```mermaid
stateDiagram-v2
    [*] --> Stopped: construct
    Stopped --> Starting: start()
    Starting --> Started: transport ready
    Starting --> Stopped: startup failure
    Started --> Stopping: stop()
    Stopping --> Stopped: I/O and callbacks drained
    Stopped --> Starting: start() again
```

Calling `start()` while already started is a no-op. Calling `stop()` while
already stopped is also a no-op.

---

## 2. What `start()` creates

Each successful start creates fresh per-run resources:

- built-in transport state;
- finite request workers;
- subscription workers;
- event callback workers;
- a timeout monitor;
- empty request, response-id, and input maps.

The callback and `ClientCreateInfo` remain the same because they are immutable
construction configuration.

```mermaid
flowchart TD
    Start[\"start()\"] --> Transport[\"Fresh built-in transport\"]
    Start --> Requests[\"Request worker pool\"]
    Start --> Subs[\"Subscription worker pool\"]
    Start --> Events[\"Event worker pool\"]
    Start --> Timeout[\"Timeout monitor\"]
```

When startup succeeds, the callback receives `Started`.

It is safe to issue a non-blocking call from that event:

```cpp
if (event.type == CppMcpClient::ClientEventType::Started) {
  client.discover();
}
```

---

## 3. What `stop()` guarantees

`stop()` is a synchronization boundary. It:

1. rejects new requests;
2. detaches inbound message delivery;
3. stops the timeout monitor;
4. removes request and MRTR input state;
5. aborts or terminates transport I/O;
6. queues one `RequestCancelled` for each unfinished request;
7. drains request/subscription workers;
8. waits for cancellation callbacks;
9. emits `Stopped`;
10. waits for the `Stopped` callback before returning.

```mermaid
sequenceDiagram
    participant App
    participant Client
    participant Transport
    participant Callback

    App->>Client: stop()
    Client->>Client: stop accepting requests
    Client->>Transport: detach handler + stop I/O
    Client->>Callback: RequestCancelled for pending work
    Callback-->>Client: callbacks return
    Client->>Callback: Stopped
    Callback-->>Client: callback returns
    Client-->>App: stop() returns
```

The important guarantee:

> No callback from the stopped run executes after `stop()` returns.

Do not call `start()` or `stop()` from inside the event callback. The client
fails those blocking lifecycle calls with `std::logic_error`. Schedule
lifecycle work on another application thread.

---

## 4. Restart is a fresh run

```cpp
client.start();
CppMcpClient::RequestHandle first = client.listTools();
client.stop();

client.start();
CppMcpClient::RequestHandle second = client.listTools();
client.stop();
```

The second start does not revive old workers or old built-in transport objects.

Old work cannot leak into the new run:

- old responses are ignored;
- old subscriptions are closed;
- old MRTR input handles are rejected;
- old request handles cannot cancel new requests.

Request and input handles remain monotonic for the lifetime of the object:

```text
run 1: request handles 1, 2, 3
run 2: request handles 4, 5, 6
```

They are not reset to one.

---

## 5. Streamable HTTP

Configure:

```cpp
info.transportKind = CppMcp::TransportKind::StreamableHttp;
info.serverUrl = "http://127.0.0.1:8080/mcp";
```

For each request, the transport:

1. creates an HTTP POST;
2. serializes one JSON-RPC object;
3. mirrors MCP routing metadata into headers;
4. accepts a JSON response or request-scoped SSE stream;
5. dispatches parsed messages to `MCPClient`.

```mermaid
flowchart LR
    Request[\"JSON-RPC request\"] --> POST[\"HTTP POST\"]
    POST --> JSON[\"application/json response\"]
    POST --> SSE[\"text/event-stream response\"]
    JSON --> Client
    SSE --> Client
```

The transport validates/uses these routing headers:

- `MCP-Protocol-Version`;
- `Mcp-Method`;
- `Mcp-Name` for Tool, Prompt, Resource, and Task-addressed methods;
- Tool `Mcp-Param-*` headers when declared by schema.

There is no standing GET event stream and no session id in this stateless
protocol.

### Authentication headers

The current built-in `StreamableHttp` transport does not expose an API for a
bearer token or arbitrary application HTTP headers. Setting
`ClientCreateInfo::serverUrl` is sufficient only for an endpoint that does not
require such headers.

For an authenticated endpoint today, choose one of these boundaries:

- implement `TransportKind::Custom` and add the authorization flow and headers
  in that transport;
- place authentication in an application-owned gateway that the built-in
  transport can call;
- use the Inspector launcher for manual testing, because Inspector accepts
  optional headers.

Do not put an access token in MCP method params, `clientInfo`, or `userData`.
Those are not HTTP authentication channels. The server's OAuth support does
not imply that the built-in `MCPClient` performs OAuth discovery, browser
authorization, token refresh, or header injection.

On request cancellation, timeout, or stop, active HTTP sessions are aborted so
a blocking SSE read cannot survive the run. If cancellation happens before a
queued request registers its session, the transport records that JSON-RPC id
and suppresses the pending send. The client does not POST
`notifications/cancelled` over Streamable HTTP; closing or suppressing the
request-scoped response stream is the protocol cancellation signal.

---

## 6. Stdio

Configure:

```cpp
info.transportKind = CppMcp::TransportKind::Stdio;
info.command = {
    "/path/to/server",
    "--stdio",
};
```

On start, the transport:

- creates stdin/stdout/stderr pipes;
- launches the child process;
- writes compact newline-delimited JSON to child stdin;
- reads one JSON-RPC object per stdout line;
- drains stderr without interpreting it as protocol data.

```mermaid
flowchart LR
    Client -->|\"JSON + newline\"| ChildIn[\"child stdin\"]
    ChildOut[\"child stdout\"] -->|\"JSON + newline\"| Client
    ChildErr[\"child stderr logs\"] --> Drain[\"drained, not parsed as MCP\"]
```

On stop, the transport closes child input, terminates/reaps the process, and
joins both reader threads.

Each restart launches a fresh child.

---

## 7. Choose the right worker counts

```cpp
info.requestThreadCount = 4;
info.subscriptionThreadCount = 2;
info.eventThreadCount = 4;
```

| Pool | Work |
| --- | --- |
| Request | Finite requests and outgoing notifications |
| Subscription | Long-lived `subscriptions/listen` calls |
| Event | Application callbacks |

Every count must be between 1 and 256. Invalid values are rejected by the
`MCPClient` constructor rather than silently clamped.

Why subscriptions have a separate pool:

```mermaid
flowchart TD
    Shared[\"One shared pool\"] --> Blocked[\"Two long subscriptions occupy all workers\"]
    Separate[\"Separate pools\"] --> Requests[\"Finite requests keep moving\"]
    Separate --> Subs[\"Subscriptions remain open\"]
```

Start with defaults. Increase counts only after measuring your workload.

---

## 8. Implement a custom transport

Set:

```cpp
auto transport = std::make_shared<MyTransport>();

info.transportKind = CppMcp::TransportKind::Custom;
info.customTransport = transport;
```

Your class derives from:

```cpp
class MyTransport final : public CppMcpClient::Transport {
 public:
  bool start() override;
  void stop() override;
  bool cancelRequest(const CppMcp::RequestId &request_id) override;
  SendResult sendMessage(std::string_view message_jsonObj) override;
};
```

### `start()`

Must:

- prepare a fresh run after any completed `stop()`;
- return true only when sends are accepted;
- not deliver messages from an earlier run.

### `stop()`

Must:

- be safe when already stopped;
- stop or join background work;
- ensure old I/O can no longer call the installed handler before returning.

### `sendMessage()`

Must:

- be thread-safe;
- send one complete serialized JSON-RPC object;
- copy `message_jsonObj` before returning if the transport queues or retains
  it;
- return `SendResult::Failed` when stopped or when I/O fails.

### `cancelRequest()`

Return true only if the transport signalled cancellation itself. If false,
`MCPClient` may send `notifications/cancelled`.

### Deliver inbound messages

Derived transports call:

```cpp
std::string inbound = readOneJsonRpcObject();
dispatchMessage(inbound);
```

`dispatchMessage()` borrows the string only for the duration of the call. The
client parses and validates it before the helper returns. When the inbound
message belongs to a transport-scoped request, pass the typed id:

```cpp
dispatchMessage(inbound, request_id);
```

The transport may use any JSON library internally—or none at all when it simply
forwards bytes. Invalid JSON, arrays, and other malformed MCP messages become a
`TransportError`; they never reach normal response/notification routing.

Do not keep a second unsynchronized copy of the message handler.

### Optional Tool definitions

Streamable HTTP-style transports that mirror Tool arguments into routing
headers may override:

```cpp
void updateToolDefinitions(
    const std::vector<CppMcp::ToolDefinition> &tools) override;
```

The vector and its values are owned by the caller only for the duration of the
call. Copy the definitions or derived routing metadata if needed later.

---

## 9. Transport ownership

For a custom transport:

```cpp
info.customTransport = transport;
```

`MCPClient` retains shared ownership. Your application may retain another
`shared_ptr`.

Do not destroy transport resources behind the client's back. Coordinate
external configuration before calling `start()`, or synchronize it explicitly
inside the transport.

---

## 10. Startup failure

If the built-in or custom transport cannot start:

- the client returns to stopped state;
- a `TransportError` event is emitted when a callback exists;
- run workers are drained;
- a later `start()` may try again.

An exception thrown by the transport's own `start()` implementation is converted
to that `TransportError` event and does not escape `MCPClient::start()`.

Missing transport configuration is different because no transport can be
created. In that case, `MCPClient::start()` resets to stopped and throws
`std::invalid_argument`:

```cpp
try {
  client.start();
} catch (const std::invalid_argument &error) {
  std::cerr << error.what() << '\n';
}
```

Examples:

- HTTP selected but `serverUrl` is empty;
- stdio selected but `command` is empty;
- custom selected but `customTransport` is null.

---

## Checkpoint

You should now understand:

1. construction does not start I/O;
2. every start creates fresh run resources;
3. stop drains old I/O and callbacks;
4. handles are never reused across runs;
5. HTTP and stdio have different transport mechanics;
6. custom transports must be restart-safe and thread-safe.

Next: [Chapter 10 — Errors, Timeouts, and Threading](10_errors_timeouts_threading.md).
