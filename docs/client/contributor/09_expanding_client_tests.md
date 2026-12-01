# Expanding the `MCPClient` Test Suite

The client fixture is an end-to-end C++ application. Pytest runs it against the
broad server fixture over both stdio and HTTP.

Client tests must prove more than a successful method call. They should prove
event type, correlation, terminal uniqueness, concurrency safety, transport
behavior, cleanup, and restart isolation.

---

## 1. Test layers

```mermaid
flowchart TD
    LIB["libCppMcp client"] --> CFIX["tests/cpp/client_fixture"]
    SFIX["tests/cpp/server_fixture"] --> CFIX
    CFIX --> PY["tests/python/test_mcp_client.py"]
    SPEC["focused tests/python/test_mcp_*.py suites"] --> SFIX
    SCHEMA["tests/python/test_mcp_schema_compliance.py"] --> SFIX
```

| Layer | Purpose |
| --- | --- |
| `tests/cpp/client_fixture/src/main.cpp` | Uses public C++ client API and asserts events/workflows. |
| `tests/python/test_mcp_client.py` | Starts HTTP fixture, invokes C++ fixture for both transports, checks summary. |
| `tests/python/test_math3d_examples.py` | Runs the sample client/server pair over stdio and HTTP, including Task polling and binary Resource decoding. |
| `tests/cpp/server_fixture/src/TestTools.cpp` and related surface files | Provide deterministic Tools, MRTR, notifications, tasks, and errors. |
| `tests/python/test_mcp_protocol_meta.py`, `test_mcp_surfaces.py`, `test_mcp_mrtr_tasks.py`, `test_mcp_security_limits.py` | Server/protocol details the client depends on. |
| `tests/python/test_mcp_schema_compliance.py` | Canonical wire schemas/examples. |

---

## 2. `EventCollector`

Fixture collector:

- stores copied ClientEvents under mutex;
- records callback thread ids;
- notifies condition variable;
- waits for terminal/type/count;
- counts terminal events;
- detects generic notification method.

Wait methods use condition loops and deadlines.

Do not use arbitrary long sleeps to wait for events.

Use short sleeps only to deliberately create an in-flight race, such as issuing
cancel shortly after long Tool starts.

---

## 3. Test callback

`handleFixtureEvent()` is a named callback function bound to the fixture state.

It:

- issues listPrompts from Started to prove callback reentrancy;
- sleeps briefly on completion to prove multiple event workers;
- pushes every event.

Avoid long inline lambdas.

When modifying callback behavior, preserve thread-safety and fixture determinism.

---

## 4. Broad suite

`runSuite()` covers:

- discovery type and userData;
- request issued from callback;
- Tool list;
- HTTP Tool header schema behavior;
- Resources/Templates/Prompts;
- concurrent extension calls;
- sampling/elicitation/roots MRTR;
- CustomRequest and malformed custom request;
- progress;
- generic notification;
- subscription acknowledgement/list change/cancel;
- unknown method failure;
- timeout;
- explicit cancellation;
- multi-thread callback dispatch.

This suite is intentionally broad. Add feature in logical location and update
summary boolean only for stable top-level evidence.

---

## 5. Restart suite

`runRestartSuite()` creates simultaneously:

- slow active network request;
- pending elicitation input;
- active subscription.

Then stop and asserts:

- all three RequestCancelled;
- exactly one terminal each;
- stale input rejected;
- calls while stopped return zero;
- exactly one Stopped;
- no callbacks after stop returns.

Then restart and asserts:

- exactly second Started despite duplicate start call;
- callback-issued request completes;
- handles are fresh/increasing;
- new request completes;
- stale request handle cancel false;
- stale input false;
- duplicate stop no extra event;
- exactly second Stopped.

Any lifecycle change should extend this rather than create weaker isolated test.

---

## 6. Adding a new request helper test

Suppose adding `listWidgets()`.

1. Add deterministic method to server fixture or extension handler.
2. Call public helper in `runSuite`.
3. Require nonzero handle.
4. Wait terminal.
5. Require expected type/method/result shape.
6. Add invalid/error path.
7. Ensure both transports.
8. Document public helper.

If method core schema, add schema/spec coverage too.

---

## 7. Adding a new event type

1. Add enum and classifier.
2. Make server fixture emit exact message.
3. Wait for event type.
4. Assert:
   - method;
   - requestHandle correlation;
   - userData;
   - inputHandle if relevant;
   - data shape.
5. Assert terminal request still occurs if nonterminal event.
6. Add malformed/unknown fallback regression.
7. Add summary flag and Python assertions when useful.
8. Update user/contributor docs.

---

## 8. Adding MRTR coverage

For known/custom input:

1. Server Tool returns InputRequiredResult first call.
2. Include stable requestState.
3. Client waits expected event.
4. Assert original handle/userData/method/request object.
5. Build response.
6. `provideInput`.
7. Wait original terminal handle.
8. Assert response and requestState reached retry.

Negative:

- malformed request object;
- malformed params;
- rejectInput;
- timeout while AwaitingInput;
- cancel while AwaitingInput;
- stop while AwaitingInput;
- stale input after terminal/restart;
- multiple input ordering.

For CustomRequest also declare extension capability in fixture create info.

---

## 9. Adding notification coverage

Request-scoped notification:

- include progress token;
- wait notification;
- assert correlated handle/userData;
- wait terminal.

Subscription:

- open listen;
- wait SubscriptionStarted;
- assert accepted filter and subscription id;
- trigger server mutation/update;
- wait specialized/Generic event;
- assert listen handle/userData;
- cancel and one terminal.

Unknown notification:

- assert GenericNotification and method;
- no input handle;
- no response expected.

---

## 10. Adding transport coverage

HTTP-specific:

- server path parsing;
- routing headers;
- Tool param headers;
- JSON versus SSE;
- cancellation abort;
- stream close;
- stop with active session;
- restart.

Stdio-specific:

- command/args;
- newline framing;
- stdout JSON only;
- stderr drain;
- broken child/send failure;
- stop/reap;
- restart child.

Prefer exercising through public MCPClient. Add lower-level tests only when
behavior cannot be triggered otherwise.

---

## 11. Concurrency tests

Useful invariants:

- multiple concurrent finite requests complete;
- callback thread count >= 2 when configured;
- callback can issue request;
- only one terminal event under cancel/response race;
- stop drains callbacks;
- no stale events after restart;
- stale queued task cannot send after removal.

Avoid tests that assume response ordering.

Use handle-based waits.

---

## 12. Failure tests

Every feature should include meaningful negative:

- zero handle while stopped;
- unknown method -> RequestFailed;
- malformed MRTR -> RequestFailed;
- timeout -> RequestTimedOut;
- cancel -> RequestCancelled;
- duplicate cancel false;
- missing capability server error;
- invalid params server error;
- startup failure TransportError;
- stale handle/input false.

Check both event type and payload shape/message when stable.

---

## 13. Schema compliance interaction

Canonical core InputRequest union includes only sampling, elicitation, roots.

CustomRequest is extension behavior and should not be validated as core
InputRequest.

For core MRTR:

- concrete request type;
- `InputRequest` union;
- concrete response type;
- `InputResponse` union;
- containing result response.

For extension custom:

- validate generic Request structural shape semantically;
- do not assert core union accepts it;
- document extension capability.

---

## 14. Python harness responsibilities

`test_mcp_client.py`:

- resolves packaged binaries;
- starts HTTP server and waits port;
- invokes fixture with timeout;
- surfaces stderr/stdout on nonzero;
- parses JSON summary;
- asserts stable coverage flags.

Do not duplicate C++ event details in Python. C++ fixture should fail with exact
reason; Python checks broad evidence and transport mode.

---

## 15. Test output discipline

`mcp_test_client` stdout must contain only final JSON summary.

Failures/logging go stderr.

Stdio child server stdout is protocol channel.

Do not add debug `std::cout` before summary in fixture.

The `console_client` example may print human output because it is not protocol
fixture.

---

## 16. Running tests

Focused:

```bash
./build.sh --release-only host
python3 -m pytest -q tests/python/test_mcp_client.py
```

One transport:

```bash
python3 -m pytest -q \
  tests/python/test_mcp_client.py::test_http_client_suite_test_mcp_server
```

Full:

```bash
./check_style.sh
./build.sh
python3 -m pytest -q tests/python
```

---

## 17. New test checklist

1. Deterministic.
2. Uses public API when possible.
3. Runs stdio and HTTP unless specific.
4. Asserts nonzero handle.
5. Asserts event type.
6. Asserts correlation.
7. Asserts payload shape.
8. Asserts exactly one terminal event.
9. Includes negative case.
10. Cleans processes/subscriptions.
11. Does not rely on ordering/sleep.
12. Updates docs.
13. Passes style, focused, full tests.

---

Return to [Client Contributor Start](00_start_here_for_contributors.md).
