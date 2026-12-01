# Client Architecture in `libCppMcp`

This chapter explains the client from construction to terminal event. It focuses
on ownership and responsibility boundaries before diving into locks or
transport details.

---

## 1. Smallest useful picture

```mermaid
flowchart LR
    APP["Application"] --> FACADE["MCPClient"]
    FACADE --> IMPL["MCPClient::Impl"]
    IMPL --> RUN["RunResources"]
    IMPL --> META["RequestMetadata"]
    RUN --> REQ["Request pool"]
    RUN --> SUB["Subscription pool"]
    RUN --> EVT["Event pool"]
    RUN --> TRANSPORT["Transport"]
    TRANSPORT <--> SERVER["MCP server"]
```

The facade exposes MCP concepts. `Impl` owns behavior. `RunResources` owns
everything that must be fresh after stop/start.

---

## 2. Construction order

`MCPClient` constructs `Impl`:

```cpp
MCPClient::MCPClient(ClientCreateInfo info)
    : impl_(std::make_unique<Impl>(this, std::move(info))) {}
```

`Impl` stores lifecycle and per-run orchestration. `RequestTracker` stores the
logical request state machine: request handles, JSON-RPC IDs, pending MRTR
inputs, deadlines, and terminal transitions.

- `owner_`: facade address passed to callbacks;
- `create_info_`: immutable configuration reused on each run;
- `metadata_`: immutable protocol/client/capability injector;
- `event_callback_`: immutable application callback;
- effective default timeout;
- lifetime-persistent `RequestTracker`.

Construction does not create built-in transports or worker pools. That happens
in `start()`.

Why defer run resources?

- a stopped client should have no active I/O;
- restart must create fresh built-in transport state;
- `ThreadPool::join()` is terminal, so pools cannot be reused;
- old run state must not be visible to a new run.

---

## 3. `ClientCreateInfo` is immutable configuration

The public struct contains:

- typed client `Implementation` metadata;
- transport selection;
- typed `ClientCapabilities`;
- protocol version;
- event callback;
- request/subscription/event worker counts;
- default request timeout.

`Impl` moves the callback out of `create_info_`. Do not later read
`create_info_.eventCallback`; `event_callback_` is authoritative.

Construction validates the protocol version, all worker counts, implementation
metadata, and client capabilities. `MCPClient::Impl` converts the typed
`Implementation` and `ClientCapabilities` exactly once into private wire JSON.
Every serialized `_jsonObj` setting must parse as an object; extension
identifiers must use a prefixed `_meta`-style key such as
`io.modelcontextprotocol/tasks`. This prevents the client from constructing
requests the server must reject as malformed metadata.

Built-in transports are constructed from the remaining config on every start:

```mermaid
flowchart TD
    KIND{"transportKind"}
    KIND -->|HTTP| HTTP["new PocoClientTransport(serverUrl, version)"]
    KIND -->|stdio| STDIO["new StdioClientTransport(command)"]
    KIND -->|custom| CUSTOM["reuse customTransport shared_ptr"]
```

Custom transport is the exception: the application-provided instance is reused,
so it must implement fresh start after stop itself.

---

## 4. `RequestMetadata`

`RequestMetadata` stores:

- effective protocol version;
- clientInfo;
- clientCapabilities.

`inject(params)` ensures `params` and `params._meta` are objects, then writes
the three framework-owned fields.

```mermaid
flowchart LR
    PARAMS["Method params"] --> INJECT["RequestMetadata.inject()"]
    INJECT --> META["_meta"]
    META --> VERSION["protocolVersion"]
    META --> INFO["clientInfo"]
    META --> CAPS["clientCapabilities"]
```

Application `_meta` fields such as `progressToken` or log level survive because
injection updates required members rather than replacing the whole object.

Contributor rule: keep required metadata injection centralized. Do not duplicate
it in every convenience method or transport.

---

## 5. Per-run ownership

`RunResources` contains:

- run generation;
- transport;
- request pool;
- subscription pool;
- event pool;
- stopping flag;
- timeout thread;
- callback drain mutex/condition/count.

```mermaid
classDiagram
    class MCPClientImpl {
      create_info_
      metadata_
      event_callback_
      run_
      request_tracker_
    }
    class RequestTracker {
      requests_
      requestsById_
      inputs_
      handle counters
    }
    class RunResources {
      generation
      transport
      request_pool
      subscription_pool
      event_pool
      timeout_thread
      pending_callbacks
    }
    MCPClientImpl "1" --> "0..1" RunResources
    MCPClientImpl "1" --> "1" RequestTracker
```

The run generation is captured by the transport message dispatcher. An inbound
message is accepted only if the generation still identifies the active started
run.

This prevents a late message from an old transport from affecting new state.

---

## 6. Request state

One `PendingRequest` represents one application logical request.

It stores:

- lifetime-unique handle;
- `user_data`;
- method;
- original params;
- effective timeout;
- state;
- current JSON-RPC id/key;
- deadline;
- MRTR requestState;
- accumulated input responses;
- pending input handles;
- round-trip count.

Internal states:

```mermaid
stateDiagram-v2
    [*] --> Preparing
    Preparing --> AwaitingResponse: scheduleAttempt
    AwaitingResponse --> [*]: complete / fail / timeout / cancel
    AwaitingResponse --> AwaitingInput: input_required with requests
    AwaitingResponse --> Preparing: input_required with state only
    AwaitingInput --> Preparing: all input supplied
    AwaitingInput --> [*]: reject / timeout / cancel
    AwaitingResponse --> Subscribed: subscription acknowledgement
    Subscribed --> [*]: response / stream close / cancel / stop
```

Inside `RequestTracker`, `requests_` maps logical handle to state and
`requestsById_` maps the current wire id to its logical handle. The tracker
persists across runs so request, wire, and input handles are never reset and
cannot collide with stale application state.

One logical request may have multiple JSON-RPC ids during MRTR, but only one
logical handle.

---

## 7. Input state

`PendingInput` maps an `InputHandle` to:

- parent request handle;
- server-assigned input key;
- input method.

`RequestTracker::inputs_` is separate from `requests_` so `provideInput()` can
resolve directly from an input handle.

Known canonical MRTR methods are parsed into private `PendingInput` state before
dispatch so later responses can be validated against the exact request. The
public event remains lean: `event.data_jsonval` contains the key, complete
request, and optional request state. Extension-defined methods use
`CustomRequest` and the same neutral serialized boundary.

The parent `PendingRequest::pending_inputs` set supports:

- determining when every input is answered;
- clearing all input handles on request termination;
- rejecting stale handles after stop/cancel/timeout.

---

## 8. Outbound flow

`call()`:

1. verifies a started run and nonempty method;
2. allocates a lifetime-unique request handle;
3. stores `PendingRequest`;
4. calls `scheduleAttempt()`;
5. returns immediately.

`scheduleAttempt()`:

1. checks the active run;
2. builds params from original params;
3. adds accumulated MRTR responses/state;
4. injects request metadata;
5. allocates a new JSON-RPC id;
6. sets deadline/state;
7. inserts the wire-id mapping;
8. builds JSON-RPC request;
9. chooses request or subscription pool;
10. submits the named `sendAttempt()` method to the request pool.

```mermaid
sequenceDiagram
    participant App
    participant Impl
    participant Pool
    participant Transport

    App->>Impl: call(method, params)
    Impl->>Tracker: addRequest
    Impl->>Tracker: prepareAttempt
    Impl->>Pool: sendAttempt()
    Impl-->>App: RequestHandle
    Pool->>Transport: sendMessage(request)
```

The application returns before transport send completes.

---

## 9. Inbound flow

Transport calls `dispatchMessage()`, which invokes the installed
`onInboundMessage()` method. HTTP also supplies the originating POST request id
as transport context; stdio normally supplies null.

`onInboundMessage()` classifies:

| Shape | Action |
| --- | --- |
| method + id | unsupported server-initiated request -> `TransportError` |
| method only | notification routing |
| id only | response routing |
| otherwise | unclassifiable -> `TransportError` |

Responses:

1. validate id;
2. ask `RequestTracker` to find the logical handle through the current wire-id
   mapping;
3. inspect error/result;
4. detect subscription response or `input_required`;
5. remove request or transition state;
6. update HTTP Tool header schema cache if needed;
7. emit terminal event or process MRTR.

Notifications:

1. classify method to event type;
2. use params as event data;
3. correlate progress token when possible;
4. correlate subscription id when possible;
5. mark subscription state on acknowledgement;
6. dispatch event.

---

## 10. Event dispatch

`dispatchEvent()`:

1. ignores empty callback or nonowned run;
2. copies the immutable callback;
3. increments per-run pending callback count;
4. submits the named `invokeEventCallback()` method;
5. `invokeEventCallback()` invokes the callback with the facade reference;
6. catches application exceptions;
7. decrements count and notifies drain waiter.

Application exceptions must not terminate client workers.

The event pool is separate from request workers so a slow callback does not
block response parsing or HTTP sends. It can still exhaust event workers, which
is why documentation tells users to keep callbacks short.

---

## 11. Convenience methods

Methods such as `listTools()` or `getTask()` only construct method-specific
params and call the generic internal `call()`.

Examples:

```cpp
RequestHandle MCPClient::Impl::listTools(void *user_data,
                                         double timeout_seconds) {
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ToolsList),
                    jsoncons::json::object(), user_data, timeout_seconds);
}
```

Contributor rule: do not create a separate response path per convenience
method. All requests share correlation, timeout, terminal-event, and MRTR logic.
`jsoncons` in this snippet is private implementation state; it must never move
into `libCppMcp/include` or an installed target dependency.

---

## 12. Architectural failure shields

When reviewing a change, check:

- Is state tied to `RunResources` if it must reset after stop?
- Is a handle lifetime-global if stale collision would be dangerous?
- Does an accepted request still receive exactly one terminal event?
- Can a late old-run message enter new request maps?
- Does stop still drain callbacks?
- Is metadata injection centralized?
- Is transport-specific logic kept out of generic request handling?
- Does the facade remain a one-call passthrough?

---

Continue to [Lifecycle and Concurrency](02_lifecycle_and_concurrency.md).
