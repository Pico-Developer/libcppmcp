# Expanding the `libCppMcp` Test Suite

## Beginner orientation — testing a stateless MCP implementation

MCP tests need to prove more than ordinary C++ behavior. They must prove the
wire protocol: JSON-RPC shapes, MCP method names, per-request `_meta`, transport
headers, capability admission, auth/rate-limit failures, progress streams,
subscriptions, tasks, and MRTR continuation. This repository targets MCP draft
**2026-07-28**, so tests should also prevent accidental return to session-based
or initialize-era behavior.

- **Why this document matters:** contributors need a repeatable recipe for
  adding focused tests without duplicating harness code or weakening stateless
  protocol coverage.
- **What this document covers:** where tests live, how the C++ fixture server is
  extended, how Python harness helpers are reused, which assertions to add for
  each feature type, and how to run/verify the result.
- **How to use it:** start with the decision table in Chapter 2, add the smallest
  deterministic fixture behavior needed, then add protocol assertions in the
  appropriate pytest file.

---

## Chapter 1 — Test layers in this repository

```mermaid
flowchart TD
    CXX[libCppMcp C++ library] --> FIXTURE[tests/cpp/server_fixture]
    CXX --> CLIENTFIX[tests/cpp/client_fixture]
    SPEC[local MCP schema 2026-07-28] --> VALIDATOR[mcp_schema_validator]
    CXX --> BASH[examples/bash_shell/server]
    FIXTURE --> PY1[test_test_mcp_server.py]
    FIXTURE --> PY2[focused MCP protocol suites]
    FIXTURE --> SCHEMA[test_mcp_schema_compliance.py]
    VALIDATOR --> SCHEMA
    CLIENTFIX --> PY3[test_mcp_client.py]
    BASH --> PY4[test_bash_shell_mcp_server.py]
    CXX --> MATH["examples/math3d/server + examples/math3d/client"]
    MATH --> PY5[test_math3d_examples.py]
    BASH --> INSPECTOR[Inspector smoke/Web UI tests]
```

| Layer | Add coverage here when... |
| --- | --- |
| `tests/cpp/server_fixture/src/` | You need deterministic server behavior to exercise protocol/library features. |
| `tests/python/test_test_mcp_server.py` | You need integration coverage for fixture-server behavior across stdio and HTTP. |
| Focused `tests/python/test_mcp_*.py` protocol suites | You need explicit MCP method/error/capability/header coverage. |
| `tests/python/test_mcp_schema_compliance.py` | You need canonical JSON Schema validation, union coverage, spec-example checks, or a regression proving an emitted wire object remains schema-valid. |
| `tests/cpp/schema_validator` | You need to change the persistent test-only Draft 2020-12 validator process. |
| `tests/cpp/client_fixture/src/main.cpp` and `tests/python/test_mcp_client.py` | You changed client APIs, asynchronous events, request correlation, MRTR client fulfillment, or client transports. |
| `examples/bash_shell/server` and `tests/python/test_bash_shell_mcp_server.py` | Public API changes affect the reference application or user-facing examples. |
| `examples/math3d/server`, `examples/math3d/client`, and `tests/python/test_math3d_examples.py` | Task execution, matrix validation, example packaging, or binary Resource behavior changes. |
| Inspector tests | You need confidence the packaged reference server is usable by MCP Inspector. |

Prefer adding protocol assertions to existing suites before creating a new test
file. Create a new file only when an existing suite would become confusing or too
large.

---

## Chapter 2 — Decide what kind of test you need

| Change type | Fixture change | Python assertions |
| --- | --- | --- |
| New Tool behavior | Add or modify a deterministic `Tool` in `tests/cpp/server_fixture/src/TestTools.cpp`. | Assert `tools/list`, `tools/call`, schema shape, success content, and invalid args. |
| New Resource behavior | Add a `Resource`, `ResourceProvider`, or `ResourceTemplate`. | Assert `resources/list`, `resources/read`, template listing, owner/principal isolation, and not-found errors. |
| New Prompt or Completion behavior | Add a `Prompt` or `CompletionProvider`. | Assert list/get/complete results and argument validation failures. |
| Progress/subscription behavior | Add a fixture operation that emits known notifications. | Assert request-scoped SSE progress and/or `subscriptions/listen` delivery with filters. |
| Task behavior | Add a task-capable fixture tool. | Assert `CreateTaskResult`, `tasks/get`, required/partial `tasks/update.inputResponses_jsonObj`, `tasks/cancel`, task notifications without `resultType`, lifetime-unique input keys, and owner mismatch. |
| MRTR behavior | Add fixture code that returns typed `InputRequiredResult`. | Assert canonical/custom input requests, strict rejection of malformed or unsupported requests, echoed ephemeral `requestState`, and retry continuation. |
| Auth/rate limit behavior | Add environment-controlled fixture settings when needed. | Assert HTTP status, JSON-RPC error code/data, principal isolation, and retry metadata. |
| Transport behavior | Usually no object fixture needed. | Assert stdio framing or HTTP status/header/body behavior directly. |

Every behavior test should include at least one negative assertion: missing
capability, invalid params, unauthorized principal, missing object, bad header,
or rejected stale/legacy request.

---

## Chapter 3 — Use the local specification as the source of truth

The authoritative schema for this repository is:

```text
~/develop/modelcontextprotocol/schema/2026-07-28/schema.json
```

Do not copy schema fragments into Python tests. The
`McpSpecSchemaValidator` fixture starts the packaged
native Release package's `bin/mcp_schema_validator` once and sends compact
JSONL requests to it:

```json
{"type":"CallToolResultResponse","instance":{"jsonrpc":"2.0","id":"1","result":{}}}
```

The validator selects `$defs[type]`, attaches the full `$defs` table, compiles
it as Draft 2020-12, and returns structured validation errors. Add tests at
three levels:

1. **Concrete type** — for example `CreateMessageRequest`.
2. **Protocol union** — for example `InputRequest`.
3. **Real containing message** — for example `CallToolResultResponse`.

This catches both malformed objects and incorrect placement inside a larger
message. The suite also validates every JSON file under the canonical
`examples/` tree and contains a drift guard for the `ClientRequest` union.

Run it directly:

```bash
MCP_SPEC_ROOT=~/develop/modelcontextprotocol \
  python3 -m pytest -q tests/python/test_mcp_schema_compliance.py
```

Set `MCP_SCHEMA_VALIDATOR_BIN` only when the validator is outside the native
Release package.
Missing schema or validator files fail the test session rather than skipping
compliance checks.

Remember that the canonical schemas are intentionally open in several places.
A normative prose rule may require a separate assertion even when an extension
field is schema-valid. Pair schema checks with targeted semantic assertions for
requirements such as where `serverInfo` belongs or which HTTP status accompanies
an error.

---

## Chapter 4 — Extending the C++ fixture server

The files under `tests/cpp/server_fixture/src/` should stay deterministic. Avoid depending on
wall-clock timing, host-specific files, network access, or environment variables
unless the test explicitly sets them.

Recommended fixture pattern:

1. Add a small Tool/Resource/Prompt/Provider class near related fixture classes.
2. Keep names stable and descriptive, such as `test_progress_tool` or
   `test_owned_resource`.
3. Return JSON content with exact fields the Python test can assert.
4. Use environment variables only for mode switches that tests need to control,
   such as enabling OAuth, auth callbacks, or rate-limit settings.
5. Register the fixture object in the same startup path as related features.
6. If the object emits notifications, make the payload include deterministic ids
   or counters.

Do not add production-only behavior to the fixture. The fixture is a protocol
instrument: it should make edge cases easy to trigger and easy to assert.

---

## Chapter 5 — Reusing Python harness helpers

The reusable harness under `tests/python/_harness/` provides:

- `StdioClient` for newline-delimited JSON-RPC over a child process;
- `HttpClient` for Streamable HTTP POST/SSE behavior;
- `discover_server(...)` for `server/discover` and per-request client
  configuration;
- event storage helpers for responses and notifications;
- task helpers such as `poll_task(...)`;
- free-port selection for parallel HTTP tests.

`tests/python/_harness/integration.py` contains shared focused-integration constants
and helpers but deliberately contains no pytest tests. Focused modules use
explicit imports so their dependencies and collected coverage remain visible.

When adding tests:

```python
@pytest.mark.parametrize("transport", ["stdio", "http"])
def test_my_feature(transport):
    client = _make_discovered(transport)
    try:
        result = _tool_call(client, "my_tool", {"value": 1})
        assert result["content"][0]["text"] == "expected"
    finally:
        client.close()
```

Use both transports unless the behavior is truly transport-specific. If a test
is HTTP-only, name that clearly and assert HTTP status as well as JSON-RPC error
shape.

---

## Chapter 6 — Assertions that make MCP tests useful

Good MCP tests assert both framework semantics and wire shape.

For success paths, assert:

- `result` exists and `error` does not;
- method-specific result fields use the exact expected names;
- content arrays use valid MCP content item shapes;
- discovery advertises capabilities only when appropriate;
- `_meta`-dependent behavior changes when client capabilities change;
- task/progress/subscription ids are present and stable enough to use.

For failure paths, assert:

- the JSON-RPC error code;
- important `error.data_jsonval` fields, such as retry metadata or protocol
  admission details;
- no unrelated notifications were broadcast;
- no task/resource owned by one principal is visible to another principal;
- legacy or batch behavior is rejected rather than silently accepted.

Avoid assertions that depend on map ordering, thread scheduling, or arbitrary
sleep duration. Prefer polling helpers with deadlines.

---

## Chapter 7 — Adding coverage by feature area

### Tools

Add tests for:

1. `tools/list` metadata and schemas;
2. normal `tools/call` result;
3. invalid/missing arguments;
4. domain failure returned as `isError: true` when the tool ran normally;
5. authorization/rate-limit denial when applicable.

### Resources and templates

Add tests for:

1. `resources/list` and template list shapes;
2. `resources/read` success;
3. unknown URI failure;
4. principal/owner-scoped visibility;
5. `notifications/resources/list_changed` or `notifications/resources/updated`
   when registry/data changes.

### Prompts and Completion

Add tests for:

1. prompt list metadata;
2. prompt argument validation;
3. returned message roles/content;
4. completion reference types;
5. completion bounds, prefixes, and invalid references.

### Progress, subscriptions, and cancellation

Add tests for:

1. no progress without a progress token;
2. monotonic progress delivery;
3. stale or duplicate progress suppression;
4. subscription acknowledgment metadata;
5. scoped list/resource/task notifications;
6. cancellation notification routing.

### Tasks and MRTR

Add tests for:

1. task creation only when the client declares the tasks extension;
2. synchronous fallback for optional task-capable tools when allowed;
3. `tasks/get`, `tasks/update`, and `tasks/cancel` errors;
4. principal isolation;
5. task `input_required` shape and outstanding `inputRequests` without
   client-visible `requestState`;
6. partial task updates and unknown/already-answered key handling;
7. ephemeral MRTR `requestState` echo and continuation;
8. capability-based sanitization of sampling, elicitation, and roots requests.

### Auth and rate limiting

Add tests for:

1. missing/invalid token;
2. required scopes;
3. custom auth callback denial;
4. method/object/principal rate-limit rules;
5. `retryAfterMs` and related error data;
6. behavior differences between stdio and HTTP when auth only applies to HTTP.

Existing fixture toggles in `tests/cpp/server_fixture` include:

- `MCP_TEST_ENABLE_RATE_LIMIT=1` for a strict method rule on `tools/call`;
- `MCP_TEST_ENABLE_OBJECT_RATE_LIMIT=1` for a strict object rule on `test_echo`.

The focused spec-coverage loop is:

```bash
python3 -m pytest -q tests/python/test_mcp_security_limits.py -k "rate_limiting"
```

---

## Chapter 8 — Running the right tests

Build first:

```bash
./build.sh
```

Run a targeted test while iterating:

```bash
python3 -m pytest -q tests/python/test_mcp_surfaces.py::test_name_here
```

Run the complete non-Inspector pytest suite before finishing:

```bash
./test.sh --mode automated
```

Run Inspector smoke tests when the reference server, packaging, or transport
behavior changes:

```bash
./test.sh --mode inspector --inspector-transport all --inspector-run automated
```

`scripts/start_inspector.sh` is the separate user-facing launcher for arbitrary
MCP servers. It prompts for a stdio executable or an already-running HTTP
endpoint and writes a temporary `protocolEra: "modern"` configuration through
`scripts/inspector_tools.py`. Keep it independent of fixture-specific assertions:
`test.sh` owns repeatable repository tests, while `start_inspector.sh` owns
manual exploration of application servers.

`test.sh` requires Node.js 22.19 or newer and the tested
`@modelcontextprotocol/inspector@2.0.0` release. It searches
`MCP_INSPECTOR_BIN`, `PATH`, the repository or user install cache, and an
existing npm `_npx` cache. Incompatible Inspector versions are ignored. If no
compatible executable is available, an interactive run asks before
downloading the pinned release. It never runs an implicit `npx -y`.

For CI or another unattended run, approve the user-cache installation
explicitly:

```bash
./test.sh --mode inspector --inspector-transport all \
  --inspector-run automated --yes
```

`--auto-accept` is an equivalent spelling. Without one of these approvals, a
non-interactive run fails with installation instructions instead of accessing
the network.
Set `MCP_INSPECTOR_BIN` when testing a specific Inspector 2.0.0 executable.
The resolver rejects other package versions instead of launching a client that
still uses the removed `initialize` handshake.

The automated and interactive runners create temporary read-only Inspector
configuration files with `protocolEra: "modern"`. This is required for
Inspector 2 to use `server/discover` and the MCP 2026-07-28 request metadata
envelope. Do not reintroduce the previous protocol-error `pytest.skip` path:
external Inspector failures are real test failures.

Only tests that launch the external tool carry the `inspector` marker. Pure
helper and resolver tests stay in the default suite so they remain covered on
machines without Node.js or Inspector.

Finish with whitespace checking:

```bash
git diff --check
```

---

## Chapter 9 — Keeping tests maintainable

- Name tests after behavior, not implementation details.
- Keep helper functions small and reuse existing harness utilities.
- Keep fixture object names stable so failures are easy to search.
- Prefer exact JSON assertions for protocol shapes.
- Prefer semantic assertions for unordered lists: search by `name`, `uri`, or
  `method` before checking nested fields.
- Close clients in `finally` blocks to avoid leaking child processes or HTTP
  server processes.
- Do not hide protocol failures behind broad retries; only wait for genuinely
  asynchronous events such as tasks and SSE notifications.
- Update docs when tests encode a public behavior rule that users need to know.

---

## Chapter 10 — Review checklist for a new test

Before calling a new test complete:

1. It fails before the implementation fix or would fail if the behavior regressed.
2. It runs on both stdio and HTTP unless transport-specific.
3. It asserts success and at least one meaningful failure mode.
4. It does not depend on host-specific state or arbitrary sleeps.
5. It closes clients/processes.
6. It uses MCP 2026-07-28 terminology: discovery, request `_meta`, explicit
   principal/owner/task/subscription ids, no protocol session assumptions.
7. It does not reintroduce initialize-era aliases, JSON-RPC batch acceptance, or
   deprecated logging capability expectations.
8. The full relevant pytest suite and `git diff --check` pass.
