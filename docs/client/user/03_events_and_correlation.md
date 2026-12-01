# Chapter 03 — Events and Correlation

An event-driven client is simple once you know how to answer three questions:

1. What happened?
2. Which request did it belong to?
3. Which application object was waiting for it?

`ClientEvent` answers those questions with `type`, `requestHandle`, and
`userData`.

---

## 1. Anatomy of `ClientEvent`

```cpp
struct ClientEvent {
  ClientEventType type;
  RequestHandle requestHandle;
  InputHandle inputHandle;
  void *userData;
  std::string method;
  std::string data_jsonval;
};
```

| Field | Use |
| --- | --- |
| `type` | Selects the event category. |
| `requestHandle` | Correlates request, progress, subscription, MRTR, and terminal events. Zero means uncorrelated. |
| `inputHandle` | Identifies a pending MRTR input request. Zero for ordinary events. |
| `userData` | The exact opaque pointer supplied with the original call. |
| `method` | Original request method, notification method, or MRTR input method. |
| `data_jsonval` | Complete response, notification params, local error, or MRTR input information serialized as JSON text. |

---

## 2. Terminal request events

Every accepted request eventually emits exactly one terminal event.

```mermaid
flowchart TD
    Call["listTools() returns handle 12"] --> Pending["Request is pending"]
    Pending --> Completed["RequestCompleted"]
    Pending --> Failed["RequestFailed"]
    Pending --> TimedOut["RequestTimedOut"]
    Pending --> Cancelled["RequestCancelled"]

    style Completed fill:#e8f5e9,stroke:#2e7d32
    style Failed fill:#ffebee,stroke:#c62828
    style TimedOut fill:#fff3e0,stroke:#ef6c00
    style Cancelled fill:#f3e5f5,stroke:#6a1b9a
```

Discovery uses the specialized terminal event `Discovery`.

```cpp
switch (event.type) {
  case CppMcpClient::ClientEventType::Discovery:
  case CppMcpClient::ClientEventType::RequestCompleted:
    std::cout << "success: " << event.data_jsonval << '\n';
    break;

  case CppMcpClient::ClientEventType::RequestFailed:
  case CppMcpClient::ClientEventType::RequestTimedOut:
  case CppMcpClient::ClientEventType::RequestCancelled:
    std::cerr << "request ended: " << event.data_jsonval << '\n';
    break;

  default:
    break;
}
```

Do not assume `RequestFailed` always contains the same JSON shape:

- a server JSON-RPC error is a complete response with `error`;
- a local transport or MRTR failure is a local object containing a message.

Check the shape before reading nested fields.

---

## 3. Correlate with `RequestHandle`

```cpp
CppMcpClient::RequestHandle tools = client.listTools();
CppMcpClient::RequestHandle prompts = client.listPrompts();
```

Both requests can be active at once. Their responses may arrive in either
order.

```mermaid
sequenceDiagram
    participant App
    participant Client
    participant Server

    App->>Client: listTools()
    Client-->>App: handle 10
    App->>Client: listPrompts()
    Client-->>App: handle 11
    Client->>Server: tools/list
    Client->>Server: prompts/list
    Server-->>Client: prompts result
    Client-->>App: RequestCompleted(handle 11)
    Server-->>Client: tools result
    Client-->>App: RequestCompleted(handle 10)
```

Store the returned handle if your application needs to match a result to a
specific operation.

```cpp
if (event.requestHandle == tools) {
  // Parse tools/list.
} else if (event.requestHandle == prompts) {
  // Parse prompts/list.
}
```

Handles are:

- nonzero only when the call was accepted;
- unique for the lifetime of one `MCPClient`;
- stable through MRTR retries;
- never reused after stop/start.

---

## 4. Correlate with `userData`

Sometimes a handle-to-object map is unnecessary. You can attach your own
pointer:

```cpp
struct PendingOperation {
  std::string label;
  bool finished = false;
};

PendingOperation operation{"Load tools"};
CppMcpClient::RequestHandle handle = client.listTools(&operation);
```

Later:

```cpp
if (event.requestHandle == handle && event.userData != nullptr) {
  auto *operation = static_cast<PendingOperation *>(event.userData);
  operation->finished = true;
}
```

### Ownership rule

`MCPClient` only copies the pointer value. It does not:

- allocate the object;
- own the object;
- dereference the object;
- free the object.

The object must remain alive until the request's terminal callback has
returned.

Unsafe:

```cpp
void begin(MCPClient &client) {
  PendingOperation temporary{"unsafe"};
  client.listTools(&temporary);
}  // temporary is destroyed before the callback
```

Safer choices include:

- an object owned by your application state;
- a `std::shared_ptr` stored in a pending-operation map;
- an integer or stable key encoded indirectly through application storage.

---

## 5. Event data by category

### Terminal request

`data_jsonval` is the complete JSON-RPC response or a local error:

```cpp
std::cout << event.data_jsonval << '\n';
```

Use `ClientEventHelper::resultJsonObj()` or a feature helper for standard data.

### Notification

`data_jsonval` is the notification's `params`. Typed notification helpers
avoid manual parsing:

```cpp
if (event.type == CppMcpClient::ClientEventType::Progress) {
  const std::optional<double> progress =
      CppMcpClient::NotificationEventHelper::progress(event);
}
```

### MRTR input

`data` includes:

```json
{
  "key": "approval",
  "request": {
    "method": "elicitation/create",
    "params": {}
  },
  "requestState": "opaque-if-present"
}
```

Use `inputHandle` to respond. Never edit or interpret `requestState`; the client
echoes it automatically on retry.

---

## 6. Lifecycle and transport events

`Started` and `Stopped` use request handle zero.

```cpp
if (event.type == CppMcpClient::ClientEventType::Started) {
  // It is safe to issue non-blocking requests here.
  client.discover();
}
```

`TransportError` reports an uncorrelated transport or malformed-message
problem. A request-specific failure still receives its own terminal event.

Do not call `client.start()` or `client.stop()` inside the callback. Those
blocking lifecycle calls fail fast with `std::logic_error`; schedule them on an
application-owned thread.
Post a shutdown request to your application's main thread instead.

---

## 7. Callbacks are concurrent

`eventThreadCount` defaults to four. Two callbacks may execute simultaneously.

```mermaid
flowchart LR
    Queue["Event queue"] --> W1["Event worker 1"]
    Queue --> W2["Event worker 2"]
    Queue --> W3["Event worker 3"]
    W1 --> State["Shared application state"]
    W2 --> State
    W3 --> State
```

Protect mutable shared state:

```cpp
struct CompletionState {
  std::mutex mutex;
  std::vector<std::string> completed_jsonval;
};

void collectCompletion(CompletionState *state,
                       CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
  if (event.type == CppMcpClient::ClientEventType::RequestCompleted) {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->completed_jsonval.push_back(event.data_jsonval);
  }
  (void)client;
}

CompletionState state;
info.eventCallback =
    std::bind(collectCompletion, &state, std::placeholders::_1,
              std::placeholders::_2);
```

Keep callbacks short. Hand expensive work to your application's own executor
when possible.

---

## 8. A practical operation table

Larger clients often store a table:

```cpp
enum class OperationKind {
  Discover,
  ListTools,
  ReadResource,
};

struct PendingOperation {
  OperationKind kind;
  std::string label;
};

std::mutex pending_mutex;
std::map<CppMcpClient::RequestHandle, PendingOperation> pending;
```

Insert after a call:

```cpp
CppMcpClient::RequestHandle handle = client.listTools();
if (handle != 0) {
  std::lock_guard<std::mutex> lock(pending_mutex);
  pending.emplace(handle,
                  PendingOperation{OperationKind::ListTools, "tools"});
}
```

Erase on the terminal event. This keeps all application ownership explicit.

---

## Checkpoint

You should now understand:

1. why responses may arrive out of order;
2. how `RequestHandle` correlates them;
3. when `userData` is safe;
4. what `data_jsonval` contains for each event family;
5. why callback state must be thread-safe.

Next: [Chapter 04 — Optional Event Data Helpers](04_event_data_helpers.md).
