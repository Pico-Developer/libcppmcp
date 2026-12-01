# Client Request and Event Routing Internals

This chapter follows a request from public API through JSON-RPC construction,
transport, response correlation, event classification, and terminal cleanup.

---

## 1. Public call entry

The public facade forwards:

```cpp
RequestHandle MCPClient::call(const std::string &method,
                              const std::string &params_jsonObj,
                              void *user_data,
                              double timeout_seconds) {
  return impl_->call(method, params_jsonObj, user_data, timeout_seconds);
}
```

`Impl::call()` parses the serialized object once and rejects:

- empty method;
- malformed JSON or a non-object root;
- lifecycle not Started;
- missing run.

It returns zero for rejection.

On acceptance it allocates handle, captures user pointer/method/params/timeout,
stores it in the thread-safe `RequestTracker`, schedules an attempt, and returns
the handle.

---

## 2. Logical request versus wire attempt

One `PendingRequest` can create several wire attempts.

```mermaid
flowchart LR
    HANDLE["RequestHandle 9"] --> A1["JSON-RPC id 40"]
    A1 --> INPUT["input_required"]
    HANDLE --> A2["JSON-RPC id 41"]
    A2 --> COMPLETE["complete"]
```

`round_trips` prevents unbounded MRTR loops. Maximum is eight.

Each attempt clears previously accumulated input response map after embedding it
in params.

---

## 3. Request construction

`scheduleAttempt()` builds:

```json
{
  "jsonrpc": "2.0",
  "id": 41,
  "method": "tools/call",
  "params": {
    "name": "example",
    "arguments": {},
    "inputResponses": {},
    "requestState": "opaque",
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": {},
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

Only include:

- `inputResponses` when accumulated responses exist;
- `requestState` when nonempty.

Metadata injection is last so framework-owned required fields override malformed
application values.

---

## 4. Pool selection

Method `subscriptions/listen` uses subscription pool. Everything else uses
request pool.

```cpp
const bool subscription =
    method == toString(MethodNames::SubscriptionsListen);
```

Do not route other long operations to subscription pool merely because they can
take time. A finite HTTP request still belongs in request pool.

Tasks are server-side long-running and their client methods are finite polls or
updates.

---

## 5. Send attempt validity checks

Before transport send, `sendAttempt()` verifies:

- run still current;
- request still exists;
- current id key matches task's id key;
- state is AwaitingResponse.

This prevents queued work from sending after:

- cancellation;
- timeout;
- stop;
- MRTR state transition;
- newer attempt replacement.

If transport send returns `Failed`, `failAttempt()` repeats identity checks
before removing the request and emitting `RequestFailed`. If it returns
`StreamClosed`, `finishClosedStream()` fails only a request that is still
waiting/subscribed; a final response delivered before EOF has already removed
the request, so no duplicate terminal event appears.

---

## 6. Inbound classification

`onInboundMessage()` accepts objects only.

It also receives an optional originating request id from the transport. HTTP
always supplies this context for response-stream messages. Stdio normally
supplies null because response correlation comes from the JSON-RPC message
itself.

```mermaid
flowchart TD
    MSG["Inbound object"] --> METHOD{"string method?"}
    METHOD -->|yes| ID{"id present?"}
    ID -->|yes| UNSUPPORTED["TransportError: server-initiated request unsupported"]
    ID -->|no| NOTIFY["handleNotification"]
    METHOD -->|no| RID{"id present?"}
    RID -->|yes| RESPONSE["handleResponse"]
    RID -->|no| BAD["TransportError: unclassifiable"]
```

The client does not support arbitrary direct server-initiated JSON-RPC requests.
Client-owned standard input uses MRTR instead.

Extension-defined MRTR input becomes `CustomRequest`, not a direct JSON-RPC
request.

---

## 7. Response correlation

`handleResponse()`:

1. validates JSON-RPC id type;
2. when transport context exists, requires the response id to match the POST
   request id;
3. validates the complete JSON-RPC response shape;
4. delegates canonical id lookup and state transition to `RequestTracker`;
5. removes id mapping for non-subscription responses.

Subscriptions keep id mapping after acknowledgement so later notifications with
subscription id correlate to the same handle.

---

## 8. Error response

When message contains `error`, request is removed as `RequestFailed`, with
complete response as event data.

The client does not remap server JSON-RPC codes. Application gets wire response.

Do not collapse protocol/domain distinctions in routing.

---

## 9. Complete response

For non-input-required result:

- `server/discover` -> `Discovery`;
- all other finite methods -> `RequestCompleted`.

Event data is complete JSON-RPC response.

If method is `tools/list`, the tracker returns `result.tools` and the client
updates the HTTP transport header schema cache after releasing the tracker
mutex.

Why after lock?

Header cache has its own mutex and transport-specific work should not extend
request-state critical section.

---

## 10. Subscription response

For `subscriptions/listen`, a JSON-RPC result is terminal
`RequestCompleted`.

Normal accepted subscription first arrives as notification acknowledgement, not
result. `handleNotification()` marks state `Subscribed`.

If any synchronous response stream closes before a terminal response,
`finishClosedStream()` asks `RequestTracker` to fail the still-current attempt.
For an accepted subscription this means an unexpected SSE close becomes
`RequestFailed`. For an ordinary request whose final response was already
dispatched, there is no remaining request to fail.

Stdio listen behavior differs because `sendMessage()` writes and returns rather
than blocking while the server later writes subscription notifications to the
shared stdout channel.

---

## 11. Notification classification

`notificationEventType()` maps known methods:

| Method | Event |
| --- | --- |
| tools list changed | `ToolsListChanged` |
| prompts list changed | `PromptsListChanged` |
| resources list changed | `ResourcesListChanged` |
| resources updated | `ResourceUpdated` |
| progress | `Progress` |
| log message | `LogMessage` |
| task notification | `TaskUpdated` |
| subscription acknowledged | `SubscriptionStarted` |
| unknown valid notification | `GenericNotification` |

When adding a standard event:

1. add enum value with Doxygen;
2. add method constant if needed;
3. update classifier;
4. document payload semantics;
5. add fixture generation/assertion;
6. ensure unknown remains Generic.

---

## 12. Progress correlation

Progress params contain `progressToken`.

The client scans active requests and compares to original params `_meta` token.

On match, event receives request handle and userData.

This scan is linear in active requests. If optimizing, preserve:

- token JSON type (string or integer);
- request-lifetime cleanup;
- no stale correlation across runs;
- same token may be reused by later request after completion.

Do not add a permanent token map without handling duplicates and cleanup.

---

## 13. Subscription correlation

Notification params `_meta` may contain a subscription id. The client
canonicalizes it and asks `RequestTracker` for the current wire-id mapping.

On match:

- event handle/userData are assigned;
- acknowledgement sets request state Subscribed.

Every notification delivered on listen stream should carry this id by spec.

Unknown or malformed id leaves event uncorrelated.

---

## 14. Event payload contract

Terminal request:

- method = original method;
- data = complete response or local error;
- userData = original pointer.

Notification:

- method = notification method;
- data = params;
- handle/userData when progress/subscription correlation succeeds.

MRTR input:

- method = input request method;
- data.key;
- data.request full request;
- optional data.requestState;
- inputHandle nonzero.

Lifecycle:

- no method/handle generally;
- local payload only for TransportError.

Changing these shapes is a public API change even though `data` is JSON.

---

## 15. Request removal

`RequestTracker::removeRequestLocked()`:

1. finds request;
2. erases current id mapping;
3. clears all input handles;
4. constructs event;
5. erases request;
6. returns event for dispatch outside lock.

This helper is central terminal transition.

Do not dispatch inside it.

Do not leave input handles alive.

Do not forget id map cleanup.

---

## 16. Cancellation

`cancel(handle)` under lifecycle + state locks:

- verifies active request;
- captures current wire id;
- identifies whether wire operation active;
- removes request as `RequestCancelled`.

Outside locks:

- asks transport to cancel;
- if false, sends `notifications/cancelled`;
- dispatches terminal event.

`notify()` can safely be called because locks are released.

If transport cancellation races completion, first state remover wins.

---

## 17. Timeout

Timeout path mirrors cancellation:

- under state lock identify and remove;
- outside lock cancel wire / send notification;
- dispatch `RequestTimedOut`.

AwaitingInput has no active wire operation, so no cancellation message.

---

## 18. Convenience method review

When adding convenience method:

- validate only what is necessary to build params;
- use canonical `MethodNames`;
- normalize object arguments consistently;
- call internal generic `call`;
- add public Doxygen;
- add facade one-call forwarder;
- add focused C++ fixture call and response assertion;
- update user docs.

Avoid overloaded variants carrying old APIs. Breaking cleanup is allowed.

---

## 19. Routing failure shields

- Never reuse JSON-RPC id for retry.
- Never change logical handle during retry.
- Never emit more than one terminal event.
- Never invoke callback under state lock.
- Never let unknown notification crash classifier.
- Never treat direct server-initiated request as MRTR.
- Never lose subscription id mapping after acknowledgement.
- Never leave stale input handles after terminal event.
- Never let old run messages enter active run.

---

Continue to [Runtime Protocol Features](05_runtime_protocol_features.md).
