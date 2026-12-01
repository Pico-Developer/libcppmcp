# Client Runtime Protocol Features

This chapter covers client behavior that spans more than one simple
request/response: inline MRTR, custom input requests, notifications,
subscriptions, progress, Tasks, and cancellation.

---

## 1. Inline MRTR detection

`handleResponse()` detects:

```text
result.resultType == "input_required"
```

Instead of removing request, it:

- removes current id mapping;
- clears current id key;
- sets request state Preparing;
- releases state lock;
- calls `handleInputRequired()`.

The logical request remains in `requests_`.

---

## 2. InputRequired parsing

`handleInputRequired()`:

1. validates current run;
2. finds parent request;
3. stores string requestState;
4. reads inputRequests object or empty object;
5. rejects nonobject inputRequests;
6. if empty, sets Preparing and auto-retries;
7. otherwise sets AwaitingInput and new deadline;
8. validates every request;
9. creates input handle and `PendingInput`;
10. inserts input in global map and parent set;
11. constructs input events;
12. dispatches outside lock.

```mermaid
flowchart TD
    IR["input_required result"] --> REQS{"inputRequests object?"}
    REQS -->|no| FAIL["RequestFailed"]
    REQS -->|empty| RETRY["retry with requestState"]
    REQS -->|entries| VALIDATE["validate request entries"]
    VALIDATE --> EVENTS["create input handles/events"]
    EVENTS --> WAIT["AwaitingInput"]
```

---

## 3. Input request validation

Each entry must:

- be object;
- contain nonempty string method;
- have object params when params is present.

Malformed entry fails entire logical request. It is not forwarded to
application.

This matches generic JSON-RPC Request shape used for extension MRTR.

Known canonical methods receive stronger validation:

- `sampling/createMessage` -> `CppMcp::CreateMessageRequest`;
- `elicitation/create` -> `CppMcp::ElicitRequest`;
- `roots/list` -> `CppMcp::ListRootsRequest`.

`RequestTracker` parses these through the private `inputRequestFromJson`
adapter and stores the typed result in `PendingInput` for response validation.
The event also carries the serialized request in `event.data_jsonval`, and
`InputRequestEventHelper` returns owned typed values through the same adapter.
A malformed known request fails the logical request; it is never downgraded to
`CustomRequest`.

Sampling and roots remain in the canonical 2026-07-28 union but are deprecated
by SEP-2577 for eventual removal. The typed layer preserves them while valid
and documents the deprecation.

---

## 4. Input event classification

`inputEventType()`:

| Method | Event |
| --- | --- |
| `sampling/createMessage` | `SamplingRequest` |
| `elicitation/create` | `ElicitationRequest` |
| `roots/list` | `RootsRequest` |
| other structurally valid method | `CustomRequest` |

`CustomRequest` is not GenericNotification. It has input handle and blocks retry.

When adding a newly standardized input method, add explicit enum and classifier
before Custom fallback.

---

## 5. Providing input

`provideInput(input_handle, result)`:

1. requires active run;
2. under state lock finds and erases input;
3. finds parent in AwaitingInput;
4. stores result under server key;
5. removes input handle from parent set;
6. if set empty, changes state Preparing;
7. outside locks schedules retry.

Responses can arrive in any order.

Accumulated responses are embedded in next attempt then cleared.

The single public path takes `CppMcp::InputResponse`. Canonical alternatives
are typed; an extension-defined `CustomRequest` response uses the object-string
alternative. The private adapter validates the response against the pending
request before consuming the input handle.

---

## 6. Rejecting input

`rejectInput(input_handle, error)`:

- resolves input;
- erases it;
- removes parent request as `RequestFailed`;
- clearRequestInputsLocked removes sibling handles;
- dispatches failure.

Use when application cannot/will not fulfill workflow.

Protocol-defined decline should use `provideInput()` with decline result instead.

---

## 7. MRTR round-trip limit

`kMaxMrtrRoundTrips = 8`.

Before scheduling, if count reached limit, request fails locally.

This prevents malicious/buggy server from infinite retry loop.

If making configurable:

- add immutable ClientCreateInfo field;
- document zero/limits;
- preserve finite default;
- test limit failure;
- avoid per-request mutable setter.

---

## 8. requestState

Client treats `requestState` as an opaque string:

- stores exact value;
- includes on retry;
- does not parse/modify;
- clears when request terminates.

An empty string is still a present value and must be preserved. Absence and an
empty string are not interchangeable.

Security validation belongs to server that created state.

Do not decode it in client for convenience.

---

## 9. Progress

Progress is notification, not MRTR.

Correlation uses original request params progress token.

Progress may arrive multiple times before terminal response.

No progress state is cached after request removal.

If a progress notification has unmatched token, it still becomes Progress event
with zero request handle.

---

## 10. Logging

`notifications/message` becomes LogMessage.

Client does not filter levels locally. Server sends based on request `_meta`
logLevel.

Do not reintroduce old logging/setLevel or persistent logging capability state.

---

## 11. Subscriptions

`listen(filter)` wraps:

```json
{
  "notifications": { ... }
}
```

It uses subscription pool because HTTP send blocks consuming SSE.

Acknowledgement:

- classified `SubscriptionStarted`;
- correlated via subscription id in params `_meta`;
- sets state Subscribed;
- leaves request/id maps alive.

Subsequent stream notifications use same id correlation.

Terminal result or cancel removes request.

Unexpected HTTP stream close triggers local RequestFailed.

---

## 12. Subscription cancellation

`cancel(subscription_handle)`:

- removes request;
- for HTTP aborts active session by JSON-RPC id;
- for stdio transport returns false, so client sends notifications/cancelled;
- emits RequestCancelled.

Stop cancels subscriptions with other pending requests.

Do not special-case subscription cancellation outside generic cancel path unless
transport protocol requires it.

---

## 13. Generic notifications

Unknown notification methods map to GenericNotification.

Payload:

- method = unknown method;
- data = params or empty object;
- no input handle;
- handle only if subscription metadata correlates.

Extension docs decide application interpretation.

Malformed inbound object is TransportError before classifier.

---

## 14. Tasks

Tasks are server extension state, not client internal request state.

Client convenience methods:

- `getTask(task_id)`;
- `updateTask(task_id, input_responses)`;
- `cancelTask(task_id)`.

All are ordinary finite requests through generic call.

Client does not maintain Task cache/state machine.

Application receives owned typed `Task` values from the helpers, handles typed
`InputRequest` values, submits typed `InputResponse` maps, and stores task ids.

This is intentional:

- no hidden server state cache;
- no automatic polling policy;
- no Task ownership assumptions;
- public API remains event driven.

Task execution does not support `notifications/progress` or
`notifications/message`. Task status and final output arrive through
`tasks/get` or `notifications/tasks`.

---

## 15. Task notifications

Known task notification maps to TaskUpdated.

If delivered on subscription stream, subscription id correlation gives listen
handle/userData, not Task creation request handle.

Task id is in event data and is application correlation key.

Do not conflate requestHandle with taskId.

---

## 16. Task input versus inline MRTR

Inline MRTR:

- `input_required` is response to active request;
- client emits input events;
- app calls provideInput/rejectInput;
- client retries automatically.

Task input:

- Task object reports `status: input_required`;
- Task contains outstanding typed `InputRequest` values;
- application builds typed `InputResponse` values;
- application calls updateTask;
- server retains continuation state.

```mermaid
flowchart LR
    INLINE["Inline MRTR"] --> INPUT_HANDLE["InputHandle"]
    INPUT_HANDLE --> PROVIDE["provideInput()"]
    TASK["Task input"] --> TASK_ID["taskId"]
    TASK_ID --> UPDATE["updateTask()"]
```

Do not automatically turn Task input into `ClientEventType` input events without
an intentional public design change; current app owns Task workflow.

---

## 17. Tasks capability

Application declares:

```text
ClientCreateInfo.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"]
```

MCPClient converts the typed `ClientCapabilities` once during construction and
injects the private wire object per request.

Construction rejects malformed known capability nodes and unprefixed extension
identifiers. The runtime still treats unknown top-level capabilities as open
extension space.

Missing capability produces server MissingRequiredClientCapability error.

Client should not infer capability from prior discovery or request.

---

## 18. Custom MRTR extensions

CustomRequest supports extension-defined input methods.

Client only validates generic request structure. It does not verify extension
capability id matches method namespace.

Application should declare documented extension capability and inspect method.

If adding stronger framework validation:

- define mapping/contract;
- preserve extensibility;
- avoid hardcoding application-specific names;
- test valid unknown and malformed unknown;
- update schema compliance caveat because core InputRequest union is closed.

Current server sanitizer passes structurally valid unknown requests after known
capability gates. This is library extension behavior beyond canonical core
InputRequest union.

Document this distinction clearly; do not claim unknown input is core-spec
InputRequest.

---

## 19. Cancellation cleanup

Any terminal removal calls `clearRequestInputsLocked`.

This invalidates all InputHandles.

Late provide/reject returns false.

Stop clears `inputs_` wholesale after snapshotting request cancellations.

Timeout while AwaitingInput removes inputs and emits RequestTimedOut without
wire cancellation.

---

## 20. Runtime feature test matrix

Fixture covers:

- sampling input + response retry;
- elicitation input + response;
- roots input + response;
- custom request valid round trip;
- malformed custom request rejected with no CustomRequest event;
- multiple inputs;
- pending input cancelled by stop;
- stale input rejected after restart;
- progress correlation;
- generic notification;
- subscription acknowledgement/filter/id;
- list-changed correlation;
- subscription cancellation;
- Task server flows in spec suite;
- Task notifications in server coverage.

When changing one runtime feature, run both client suite and relevant server spec
tests.

---

## 21. Common mistakes

### Retrying after only one of several inputs

Use parent pending input set; retry only when empty.

### Keeping InputHandle after terminal request

Clear siblings in central removal.

### Treating unknown custom input as malformed

Valid generic extension request should emit CustomRequest.

### Forwarding malformed custom input

Validate method and params object before event.

### Parsing requestState

Opaque; echo only.

### Automatically polling Tasks

Would impose hidden policy/state. Keep application controlled.

### Treating subscription acknowledgement as terminal

It establishes Subscribed state; request remains active.

---

Continue to [Event Helper Architecture](06_event_helper_architecture.md).
