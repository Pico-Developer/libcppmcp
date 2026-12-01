# Client Lifecycle and Concurrency Internals

The client is restartable and concurrent. Lifecycle changes are therefore more
than setting a boolean: they create and destroy a complete run while requests,
transport calls, timeout processing, and callbacks may be active.

---

## 1. Lifecycle state machine

`LifecycleState` has four states:

```mermaid
stateDiagram-v2
    [*] --> Stopped
    Stopped --> Starting: start()
    Starting --> Started: transport start succeeds
    Starting --> Stopped: setup/start fails
    Started --> Stopping: stop()
    Stopping --> Stopped: all work and callbacks drain
```

`lifecycle_operation_mutex_` serializes complete start and stop operations.
`lifecycle_mutex_` protects current lifecycle state and `run_`.

Why two mutexes?

- operation mutex prevents overlapping start/stop procedures;
- state mutex provides short checks for request methods and inbound dispatch;
- start/stop intentionally keep the operation mutex for the complete lifecycle
  operation, but do not hold the state mutex while blocking on transport,
  callback waits, or joins.

---

## 2. Start sequence

`start()`:

1. locks operation mutex;
2. under lifecycle mutex, requires `Stopped`;
3. transitions to `Starting`;
4. creates `RunResources`;
5. stores `run_`;
6. installs a generation-bound message handler;
7. starts transport;
8. on failure, detaches/stops transport and drains pools/events;
9. starts timeout thread;
10. transitions to `Started`;
11. emits `Started`.

```mermaid
sequenceDiagram
    participant Caller
    participant Impl
    participant Run
    participant Transport
    participant Event

    Caller->>Impl: start()
    Impl->>Run: allocate transport + pools
    Impl->>Transport: setMessageHandler(generation)
    Impl->>Transport: start()
    Transport-->>Impl: true
    Impl->>Run: start timeout thread
    Impl->>Impl: state = Started
    Impl->>Event: Started
```

`makeTransport()` can throw `invalid_argument` for missing selected config.
Creation failures reset state before rethrow.

Transport `start()` exceptions are converted to startup failure and a
`TransportError` event; they do not escape.

Timeout-thread creation is also part of startup. If it fails after the
transport started, the same cleanup path detaches/stops the transport, drains
all three pools, emits `TransportError`, and returns the lifecycle to
`Stopped`. Never add a post-transport startup step without routing its failure
through this complete cleanup path.

---

## 3. Stop sequence

`stop()`:

1. locks operation mutex;
2. under lifecycle mutex, requires `Started`;
3. transitions to `Stopping`;
4. marks run stopping;
5. detaches transport message handler;
6. wakes and joins timeout thread;
7. asks `RequestTracker` to snapshot cancellation events and clear request/input
   maps;
8. stops transport;
9. queues `RequestCancelled` events;
10. joins request and subscription pools;
11. waits for all cancellation/previous callbacks;
12. queues `Stopped`;
13. waits for `Stopped`;
14. joins event pool;
15. under lifecycle mutex, clears run and sets `Stopped`.

```mermaid
flowchart TD
    STOP["stop()"] --> REJECT["state = Stopping"]
    REJECT --> DETACH["detach inbound handler"]
    DETACH --> TIMEOUT["join timeout thread"]
    TIMEOUT --> CLEAR["clear request/input maps"]
    CLEAR --> TRANSPORT["stop transport I/O"]
    TRANSPORT --> CANCEL["queue RequestCancelled"]
    CANCEL --> POOLS["join request/subscription pools"]
    POOLS --> CALLBACKS["wait callbacks"]
    CALLBACKS --> STOPPED["queue + wait Stopped"]
    STOPPED --> DONE["clear run; state = Stopped"]
```

The order matters.

An acknowledged subscription changes tracker state from `AwaitingResponse` to
`Subscribed`. Its establishment deadline no longer participates in timeout
collection. This transition must happen whether correlation came from the
transport's originating request id or from
`_meta.io.modelcontextprotocol/subscriptionId`.

### Clear request state before transport abort

An aborted HTTP send can return false. If request state remained, its worker
could emit `RequestFailed` after stop intended `RequestCancelled`. Clearing maps
first makes old workers no-op.

### Detach handler before transport stop

Old I/O may unblock while stop runs. An empty handler ensures it cannot call
into client routing after detachment.

### Drain callbacks before return

Application state referenced by callback/userData may be destroyed immediately
after stop. Callback drain makes that safe.

---

## 4. Run generations

Each run receives a monotonically increasing generation.

The transport handler is:

```cpp
std::bind(&Impl::onInboundMessage, this, run->generation,
          std::placeholders::_1, std::placeholders::_2)
```

`onInboundMessage(generation, message, request_id)` calls
`currentRun(generation)`.

The message is ignored unless:

- there is a run;
- lifecycle is `Started`;
- generation matches.

This is the stale-message shield.

Even if a custom transport violates its contract and calls a copied old handler,
the generation prevents mutation of a new run.

---

## 5. Lock inventory

| Lock | Protects |
| --- | --- |
| `lifecycle_operation_mutex_` | Whole start/stop operation |
| `lifecycle_mutex_` | `lifecycle_state_`, `run_`, generation ownership checks |
| `RequestTracker::mutex_` | requests, ids, inputs, handle counters, state transitions |
| `RunResources::callback_mutex` | pending callback count |
| `Transport::Impl::mutex_` | installed inbound handler |
| HTTP `session_mu_` | active sessions, id-to-session map, pending cancellation ids |
| stdio `write_mu_` | child stdin writes |
| ThreadPool internal mutex | queue and stopping flag |

---

## 6. Lock ordering

Public request/input/cancel paths may briefly hold `lifecycle_mutex_` while
calling a thread-safe `RequestTracker` transition, so the effective order is:

```text
lifecycle_mutex_ -> RequestTracker::mutex_
```

Do not add a reverse path. Inbound routing and timeout processing already hold a
validated `shared_ptr<RunResources>` and call `RequestTracker` without the
lifecycle mutex.

Start/stop hold `lifecycle_operation_mutex_` across the complete serialized
operation. They must not hold `lifecycle_mutex_` across:

- transport start/stop;
- thread join;
- pool join;
- callback wait.

That would block callbacks or request methods that need lifecycle checks.

---

## 7. Callback drain accounting

Before submitting `invokeEventCallback()`, `dispatchEvent()` increments
`run->pending_callbacks`.

`invokeEventCallback()` always decrements after the callback, including when
the callback throws.

```mermaid
sequenceDiagram
    participant Dispatch
    participant Pool
    participant Callback
    participant Stop

    Dispatch->>Dispatch: pending_callbacks++
    Dispatch->>Pool: submit invokeEventCallback()
    Pool->>Callback: invoke
    Callback-->>Pool: return or throw
    Pool->>Pool: pending_callbacks--
    Pool->>Stop: notify callback_cv
```

Application callback exceptions are swallowed to keep worker threads alive.

If task submission itself throws, dispatch decrements synchronously and rethrows.

`waitForCallbacks()` uses a condition loop to tolerate spurious wakeups.

---

## 8. Thread pools are per run

`ThreadPool::join()` is terminal: later submit calls are ignored.

Therefore pools are created inside `RunResources`, not as permanent Impl members.

Three pools:

- request pool: finite requests and outgoing notifications;
- subscription pool: blocking long-lived listen operations;
- event pool: application callbacks.

Separating subscriptions prevents listen streams from starving finite work.

---

## 9. Timeout thread

Each run owns one timeout thread.

It wakes every 25 ms or on `timeout_cv_` notification.

`RequestTracker::collectTimedOut()` finds expired requests under its own mutex
in:

- `AwaitingResponse`;
- `AwaitingInput`.

It removes request state and builds timeout events. Outside the lock it:

- checks run is still current;
- cancels active wire operation;
- sends cancellation notification when transport cannot cancel directly;
- dispatches `RequestTimedOut`.

The tracker returns timeout actions; `MCPClient::Impl` performs transport
cancellation, optional stdio notification fallback, and event dispatch only
after the tracker mutex is released.

---

## 10. Terminal-event races

Possible terminal competitors:

- response completion;
- JSON-RPC error;
- local send failure;
- timeout;
- explicit cancel;
- stop cancellation;
- subscription stream closure;
- MRTR rejection.

All remove request state through `RequestTracker::removeRequestLocked()`.

The first path holding `RequestTracker::mutex_` removes the request. Later paths
find no request and emit nothing.

This is the one-terminal-event mechanism.

When adding a terminal path, do not construct an event without removing request
state under the lock.

---

## 11. Callback reentrancy

Callbacks may call non-blocking APIs:

- `call`/convenience methods;
- `notify`;
- `cancel`;
- `provideInput`;
- `rejectInput`.

Client-owned request, subscription, and event workers must not call `start()` or
`stop()`. Both are blocking lifecycle operations and fail fast with
`std::logic_error` when invoked from one of those workers. For application code,
the common case is the event callback: schedule lifecycle work on an
application-owned control thread instead.

The user docs explicitly state this. If lifecycle behavior changes, update both
public Doxygen and user docs.

---

## 12. Custom transport lifecycle

Built-in transports are reconstructed each run. A custom transport shared_ptr is
reused.

Its contract:

- `start()` after completed `stop()` is fresh;
- `stop()` is idempotent;
- stop returns only when old I/O cannot deliver;
- send/cancel are thread-safe;
- empty handler detaches delivery.

Generation checking is defense in depth, not permission for a custom transport
to leak work.

---

## 13. Common lifecycle mistakes

### Reusing permanent pools

Joined pools cannot restart. Keep them in run state.

### Resetting request handle counters

This lets stale handles collide with new work. Keep counters on Impl lifetime.

### Holding lifecycle lock during callback drain

Callbacks issuing client calls can deadlock or stall. Do not do this.

### Stopping transport before detaching handler

Unblocked I/O can route old messages. Detach first.

### Letting old worker emit `RequestFailed`

Clear request maps before aborting I/O.

### Calling user callback under tracker lock

User code can reenter and deadlock. Dispatch after releasing internal locks.

---

## 14. Lifecycle test expectations

The client fixture verifies:

- request before start returns zero;
- active network request is cancelled by stop;
- active subscription is cancelled;
- pending MRTR input becomes stale;
- exactly one terminal event per old handle;
- no callback after stop returns;
- second start emits one additional `Started`;
- new request completes;
- handles increase across runs;
- stale request/input handles cannot affect new run;
- repeated start/stop are no-op;
- second `Stopped` is emitted.

Any lifecycle refactor must preserve both stdio and HTTP coverage.

---

Continue to [Client Transport Internals](03_transport_internals.md).
