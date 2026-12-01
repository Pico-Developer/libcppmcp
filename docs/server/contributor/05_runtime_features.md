# Runtime Features: Progress, Subscriptions, Tasks, MRTR, and Cancellation

## Beginner orientation — MCP, the spec, and runtime behavior

Although MCP 2026-07-28 is stateless, real servers still need runtime behavior:
progress for slow requests, subscriptions for later notifications, tasks for
long-running work, MRTR for client-owned input, and cancellation. The spec keeps
these explicit with request ids, subscription ids, task ids, progress tokens,
and `requestState` rather than hidden sessions.

`requestState` applies to ephemeral MRTR retries. Persistent task input keeps
its continuation state inside `TaskManager` and exposes only task ids,
outstanding input-request keys, and submitted input responses.

- **Why this document matters:** runtime features cross transports, server
  dispatch, handlers, user objects, and background workers.
- **What this document covers:** progress, custom notifications, subscriptions,
  cancellation, `TaskManager`, MRTR, task continuation, and runtime tests.
- **How to use it:** use it before modifying anything that can outlive one
  immediate handler method or emit server-to-client messages.

This tutorial covers server runtime features that cross handler boundaries:
progress, custom notifications, subscriptions, task execution, MRTR input
requests, and cancellation.

These features are easy to break because they involve transports, `MCPServer`,
handlers, user objects, and long-lived state. Use this guide before modifying
any runtime feature.

---

## Chapter 1 — Runtime state in a stateless protocol

MCP 2026-07-28 is stateless, but not state-free. Runtime features use explicit
ids:

- request id: inline response stream and progress routing;
- progress token: request-scoped progress admission;
- subscription id: long-lived notification stream;
- task id: long-running task identity;
- principal: owner isolation;
- `requestState`: ephemeral MRTR continuation data echoed by the client.

Never introduce hidden protocol session state to connect these concepts.

```mermaid
flowchart LR
    REQUEST[Request id] --> PROGRESS[Progress stream]
    TOKEN[Progress token] --> PROGRESS
    SUB[Subscription id] --> NOTIF[Subscription notifications]
    TASK[Task id] --> TASKSTATE[Task record]
    PRINCIPAL[Principal] --> TASKSTATE
    STATE[requestState] --> MRTR[MRTR retry]
```

---

## Chapter 2 — Progress internals

Progress starts with a client-supplied progress token in request `_meta`.
`MCPServer` records active progress state using the request stream key and token.

Flow:

1. Transport opens an SSE response for HTTP when a progress token is present.
2. Handler builds `InputContext` with typed `requestId`/`progressToken` and
   internal `streamKey`.
3. Tool/Resource/Prompt calls `sendProgress(...)`.
4. `RpcBase` forwards directly to its non-owning bound `MCPServer`.
5. `MCPServer` checks token validity and monotonic increase.
6. Transport sends `notifications/progress`.

Progress values must strictly increase for one request/token pair. State is
cleared when the request completes, so token reuse on a later request is valid.

---

## Chapter 3 — Custom notifications

`RpcBase::sendNotification(...)` allows objects to emit server-to-client
notifications through a non-owning server binding. Application objects never
own the server and do not need access to private handlers.

Use cases:

- extension notifications on the current response stream;
- test fixture behavior;
- application-specific events.

Do not use custom notifications when a standard MCP notification exists. For
standard list/resource/task changes, use handler/server APIs so subscription
filtering is applied consistently.

---

## Chapter 4 — Subscriptions internals

`SubscriptionsHandler` implements `subscriptions/listen` and routes
notifications to matching subscription streams.

It tracks filters such as:

- booleans under required `params.notifications` for tool/resource/prompt list
  changes;
- resource URIs for `notifications/resources/updated`;
- task ids plus owner/principal matching for `notifications/tasks`.

Broadcast rules:

- empty method or capability keys are no-op;
- unknown capability keys are no-op;
- list-changed notifications go only to subscribers for that capability;
- resource updates go only to subscribers for that URI;
- task updates go only to subscribers with matching task owner principal.

This prevents over-routing notifications to clients that did not opt in.
Malformed filter types are rejected rather than ignored. Task ids require the
tasks extension, and the acknowledgement echoes the accepted filter.

---

## Chapter 5 — SSE and stdio delivery differences

HTTP subscriptions use SSE sinks keyed by stream key. `subscriptions/listen`
keeps the HTTP response open and writes events as notifications arrive.

The transport first registers a pending sink, dispatches/validates the request,
and buffers the acknowledgement. It commits HTTP 200/SSE only after successful
validation, then flushes buffered messages in FIFO order. This prevents an
invalid listen request from becoming a successful SSE response and guarantees
acknowledgement-first ordering.

Stdio has one output stream. Subscription notifications, progress, and normal
responses all share stdout as newline-delimited JSON-RPC messages.

When changing subscription code, test both transports. A bug can be hidden on
stdio because there is no stream-key multiplexing.

---

## Chapter 6 — Cancellation internals

Cancellation arrives as `notifications/cancelled` with a target request id.

Flow:

1. Transport treats it as a no-response notification.
2. It is dispatched synchronously to preserve ordering.
3. `NotificationsHandler` validates params.
4. `MCPServer::onNotificationCancelCall(...)` fans out to handlers.
5. `ToolsHandler` checks tracked synchronous tool calls.
6. The tool's `cancel(stream_key, request_id)` runs if matched.

Cancellation is cooperative. The framework can route the signal, but user code
must periodically check cancellation state and stop safely.

`notifications/cancelled` bypasses rate limiting so overloaded servers can still
accept cancellation.

---

## Chapter 7 — Task execution internals

Task support is implemented by `ToolsHandler` and `TaskManager`.

Task creation requirements:

- tool execution metadata allows or requires tasks;
- current request declares `io.modelcontextprotocol/tasks` extension;
- request is a `tools/call` request with a response id;
- principal is available for task ownership, falling back to anonymous.

When task mode is selected, the initial `tools/call` returns a `CreateTaskResult`
with `resultType: "task"` and a `taskId`. The actual tool work runs separately
and task state is queried with `tasks/get`.

```mermaid
sequenceDiagram
    participant C as Client
    participant H as ToolsHandler
    participant TM as TaskManager
    participant T as Tool worker

    C->>H: tools/call with tasks extension
    H->>TM: create task(owner principal)
    H-->>C: CreateTaskResult(taskId)
    TM->>T: run tool work
    T->>TM: update status/result/input_required
    C->>TM: tasks/get(taskId)
    TM-->>C: DetailedTask
```

---

## Chapter 8 — TaskManager responsibilities

`TaskManager` owns task records and transitions. It tracks:

- task id;
- owner principal;
- status;
- result/error;
- input-required state;
- accumulated partial input responses and lifetime-unique input-request keys;
- server-owned task continuation state;
- timestamps and details for `DetailedTask` JSON;
- cancellation callbacks.

Task APIs must enforce owner isolation. A principal should not be able to read,
update, cancel, or subscribe to another principal's task.

Terminal states should clean up progress state and notify subscribers.

Task execution deliberately does not use `notifications/progress` or
`notifications/message`. The tasks specification makes task state observable
through `tasks/get` and `notifications/tasks`; this keeps task work independent
from the short-lived response stream that returned the task handle.

---

## Chapter 9 — MRTR internals

MRTR helpers live under `common/MRTR`. They support `input_required` results for:

- `sampling/createMessage`;
- `elicitation/create`;
- `roots/list`.

Handlers pass a neutral `InputContext` to Tools, Resources, and Prompts.
Surface arguments remain separate: serialized object strings for Tools, a string
map for Prompts, and none for Resources. On first call, `inputResponses` and
`requestState` are empty. On retry, fulfilled response objects are stored as
owned serialized object strings.

Callbacks return a direct `std::variant` of their typed completed result or
`InputRequiredResult`. `MCPTypesJson` performs one strict private conversion.
Malformed custom input requests, malformed canonical requests, or canonical
requests unsupported by the current client fail deterministically; no entry is
silently removed.

---

## Chapter 10 — MRTR with tasks

Tasks can enter `input_required`. The client continues the task with
`tasks/update`, providing the required `inputResponses` object. Unknown or
already-answered keys are ignored. Partial updates are acknowledged and keep
the task `input_required`; `tasks/get` exposes only unanswered requests.
Canonical sampling, elicitation, and roots responses are parsed before they are
accepted. Elicitation validation is request-aware: accepted form content must
match `requestedSchema`, and URL-mode responses must omit `content`. Malformed
known responses return `Invalid params` without consuming the outstanding
request. The server resumes work only after all outstanding keys are answered.

Do not expose task continuation state as `requestState`. The task extension and
ephemeral MRTR share structural ideas but use different continuation models:
task state is persistent and server-owned; ephemeral MRTR state is echoed by
the client when retrying the original request.

Contributors must keep these paths aligned:

- synchronous Tool/Resource/Prompt MRTR;
- task-created tool MRTR;
- task polling through `tasks/get`;
- task continuation through `tasks/update`;
- task cancellation through `tasks/cancel`.

If you change MRTR result shape, update all four surfaces and tests.

---

## Chapter 11 — Runtime feature testing matrix

Runtime changes should be tested across dimensions:

| Feature | stdio | HTTP JSON | HTTP SSE | Auth principal | Tasks extension |
| --- | --- | --- | --- | --- | --- |
| Progress | yes | no stream/drop path | yes | optional | not supported during task work |
| Subscriptions | shared stdout | n/a | yes | important | important for tasks |
| Cancellation | yes | accepted no body | accepted no body | optional | task cancel path |
| Ephemeral MRTR | yes | yes | possible with progress | optional | separate from task input |
| Task updates | yes | polling | subscription SSE | required for isolation | required |

Add regression tests for stale progress tokens, owner mismatch, unsupported
client capabilities, and terminal cleanup.
