# Chapter 10 — Errors, Timeouts, and Threading

An asynchronous client must make failures predictable. This chapter explains:

- request rejection before submission;
- JSON-RPC errors;
- Tool-level errors;
- transport errors;
- timeouts;
- cancellation;
- callback concurrency;
- safe shutdown.

---

## 1. First check the returned handle

Every request method returns zero when no request was accepted.

```cpp
CppMcpClient::RequestHandle handle = client.listTools();
if (handle == 0) {
  std::cerr << "Request was not accepted.\n";
}
```

Common reasons:

- the client is stopped;
- stop is in progress;
- a generic `call()` method name is empty or its object string is malformed;
- a convenience method received an empty required identifier;
- a Tool argument is not a serialized JSON object;
- a Task input-response key is empty or its typed response is invalid;
- a subscription extension filter contains malformed serialized JSON;
- a Resource URI or completion reference is malformed.

No terminal event is promised for handle zero because no logical request was
created.

---

## 2. A request has exactly one terminal event

```mermaid
flowchart TD
    Accepted["Nonzero RequestHandle"] --> One{"Exactly one"}
    One --> Completed
    One --> Failed
    One --> TimedOut
    One --> Cancelled
    One --> Discovery
```

Progress, subscription acknowledgements, notifications, and MRTR input events
are not terminal.

This invariant lets you clean up application state in one place:

```cpp
bool terminal(CppMcpClient::ClientEventType type) {
  using Type = CppMcpClient::ClientEventType;
  return type == Type::RequestCompleted ||
         type == Type::RequestFailed ||
         type == Type::RequestTimedOut ||
         type == Type::RequestCancelled ||
         type == Type::Discovery;
}
```

---

## 3. JSON-RPC request failure

The server may return:

```json
{
  "jsonrpc": "2.0",
  "id": 8,
  "error": {
    "code": -32602,
    "message": "Unknown tool"
  }
}
```

`MCPClient` emits `RequestFailed` and places the complete response in
`event.data_jsonval`.

```cpp
if (event.type == CppMcpClient::ClientEventType::RequestFailed) {
  const std::optional<CppMcp::JsonRpcError> error =
      CppMcpClient::ClientEventHelper::error(event);
  if (error.has_value()) {
    std::cerr << error->code << ": " << error->message << '\n';
  }
}
```

Useful standard codes include:

| Code | Meaning |
| --- | --- |
| `-32600` | Invalid JSON-RPC request |
| `-32601` | Method not found |
| `-32602` | Invalid params |
| `-32603` | Internal error |
| `-32020` | HTTP header mismatch |
| `-32021` | Missing required client capability |
| `-32022` | Unsupported protocol version |

Do not write logic that depends only on error-message text.

---

## 4. Local request failure

Some failures happen inside the client:

- transport send failed;
- malformed MRTR input;
- maximum MRTR round trips exceeded;
- subscription stream closed unexpectedly.

These also emit `RequestFailed`, but `event.data_jsonval` may contain a
local object:

```json
{
  "message": "failed to send MCP request"
}
```

Use the same helper:

```cpp
const std::optional<std::string> message =
    CppMcpClient::ClientEventHelper::errorMessage(event);
```

`errorMessage()` understands both a JSON-RPC `error.message` and the local
`{ "message": ... }` shape.

---

## 5. Tool-level error is still completion

A Tool may run normally but return:

```json
{
  "resultType": "complete",
  "isError": true,
  "content": [
    {
      "type": "text",
      "text": "File does not exist"
    }
  ]
}
```

That is a successful JSON-RPC exchange, so the event is `RequestCompleted`.

```cpp
if (CppMcpClient::ToolsEventHelper::isToolError(event)) {
  // Present the Tool's domain failure to the model/application.
}
```

This distinction allows an AI model to observe and correct a Tool error.

---

## 6. Configure timeouts

Default:

```cpp
info.requestTimeoutSeconds = 8.0;
```

Per request:

```cpp
CppMcpClient::RequestHandle handle =
    client.callTool("slow_operation", arguments, user_data, 30.0);
```

A nonpositive or non-finite per-request timeout uses the configured default.
The configured default itself falls back to the library default when it is
nonpositive or non-finite.

The logical timeout covers:

- waiting for the server response;
- waiting for MRTR input fulfillment;
- establishing a subscription and receiving `SubscriptionStarted`.

After a subscription is acknowledged, that establishment timeout no longer
applies. An idle subscription remains active until cancellation, graceful
completion, transport failure, or client shutdown.

When it expires:

- the request state is removed;
- pending input handles are invalidated;
- transport cancellation is attempted;
- `RequestTimedOut` is emitted.

---

## 7. Cancellation

```cpp
bool cancelled = client.cancel(handle);
```

Returns true only when the handle was active.

Returns false for:

- zero;
- unknown handle;
- already-terminal handle;
- prior-run handle;
- stopped client.

Successful cancellation emits `RequestCancelled` exactly once.

### Cancellation races

The response and cancellation may happen at almost the same time. The client
serializes request state so only one terminal event wins.

Your application should still tolerate either valid outcome when it initiates
cancellation near completion:

```mermaid
flowchart TD
    Race["Response and cancel race"] --> Completed["RequestCompleted wins"]
    Race --> Cancelled["RequestCancelled wins"]
    Completed --> One["Exactly one terminal event"]
    Cancelled --> One
```

---

## 8. `TransportError`

`TransportError` describes a problem not represented by one normal request
terminal response, for example:

- transport startup failed;
- malformed inbound message;
- unsupported server-initiated JSON-RPC request;
- outgoing notification send failed.

It usually has `requestHandle == 0`.

```cpp
if (event.type == CppMcpClient::ClientEventType::TransportError) {
  std::cerr
      << CppMcpClient::ClientEventHelper::errorMessage(event).value_or(
             "unknown transport error")
      << '\n';
}
```

A transport error does not automatically mean every active request has already
received a terminal event. Lifecycle code should continue tracking pending
operations until they finish, time out, are cancelled, or the client stops.

---

## 9. Callback concurrency

Callbacks can run in parallel:

```cpp
info.eventThreadCount = 4;
```

Unsafe:

```cpp
void collectUnsafely(std::vector<ClientEvent> *events, MCPClient &,
                     const ClientEvent &event) {
  events->push_back(event);  // data race
}

std::vector<ClientEvent> events;
info.eventCallback =
    std::bind(collectUnsafely, &events, std::placeholders::_1,
              std::placeholders::_2);
```

Safe:

```cpp
struct EventState {
  std::mutex mutex;
  std::vector<CppMcpClient::ClientEvent> events;
};

void collectSafely(EventState *state, CppMcpClient::MCPClient &,
                   const CppMcpClient::ClientEvent &event) {
  std::lock_guard<std::mutex> lock(state->mutex);
  state->events.push_back(event);
}

EventState state;
info.eventCallback =
    std::bind(collectSafely, &state, std::placeholders::_1,
              std::placeholders::_2);
```

Atomic counters are useful for simple state:

```cpp
std::atomic<int> completed{0};
```

---

## 10. Avoid long callbacks

Long callbacks do not hold the client's internal state lock, so network parsing
can continue. However, they still occupy an event worker.

Bad pattern:

```cpp
void slowEventHandler(MCPClient &, const ClientEvent &) {
  performTenSecondComputation();
}

info.eventCallback = slowEventHandler;
```

Better:

```cpp
void enqueueEvent(ApplicationQueue *queue, CppMcpClient::MCPClient &,
                  const CppMcpClient::ClientEvent &event) {
  queue->push(event);
}

info.eventCallback =
    std::bind(enqueueEvent, &application_queue, std::placeholders::_1,
              std::placeholders::_2);
```

Then process `application_queue` on your application's executor.

---

## 11. Safe callback actions

From a callback, you may issue non-blocking calls:

```cpp
if (event.type == CppMcpClient::ClientEventType::ToolsListChanged) {
  client.listTools();
}
```

You may fulfill MRTR:

```cpp
client.provideInput(event.inputHandle, result);
```

Do not call `stop()` in the callback. The client rejects that call with
`std::logic_error` because a callback cannot synchronously wait for its own
event pool to drain.

Instead:

```cpp
shutdown_requested.store(true);
application_condition.notify_all();
```

Let an application thread call `stop()`.

---

## 12. Shutdown ownership

Recommended owner:

```cpp
class Application {
 public:
  void run();
  void requestStop();

 private:
  std::unique_ptr<CppMcpClient::MCPClient> client_;
};
```

The owner thread:

1. constructs the client;
2. starts it;
3. runs the application loop;
4. calls stop;
5. destroys it.

Because `stop()` drains callbacks, application state referenced by callbacks can
be safely destroyed after stop returns.

---

## 13. Handle an empty callback

`eventCallback` may be empty. Requests still execute, but the application
receives no result.

This is usually useful only when:

- testing a custom transport;
- sending fire-and-forget notifications;
- temporarily embedding the client behind another internal event adapter.

Most applications should provide a callback before construction.

---

## 14. Error-handling checklist

For each submitted request:

- verify the returned handle is nonzero;
- store correlation state;
- handle every terminal event;
- distinguish Tool `isError` from `RequestFailed`;
- parse both JSON-RPC and local failure shapes;
- clean up correlation state on exactly one terminal event;
- choose a timeout appropriate for the operation;
- keep `userData` alive;
- synchronize callback-owned state.

---

## Checkpoint

You should now understand:

1. every accepted request has one terminal event;
2. server errors and local errors have different shapes;
3. Tool domain errors are completed requests;
4. timeout covers response and MRTR waiting;
5. cancellation races still produce one terminal event;
6. callbacks are concurrent and must stay short;
7. stop belongs on an application thread.

Next: [Chapter 11 — Building and Testing](11_building_testing.md).
