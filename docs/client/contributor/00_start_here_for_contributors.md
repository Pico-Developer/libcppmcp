# `libCppMcp` Client Internals Guide for Contributors

This guide is for contributors who will modify `MCPClient`, its transports, its
event model, or its tests.

If you only want to use the public client API, start with the
[Client User Guide](../user/00_start_here.md). This contributor guide assumes you
already understand `ClientCreateInfo`, `ClientEvent`, `RequestHandle`, and the
basic MCP client/server relationship.

---

## Recommended reading order

1. [Start here for client contributors](00_start_here_for_contributors.md)
2. [Client architecture](01_client_architecture.md)
3. [Lifecycle and concurrency](02_lifecycle_and_concurrency.md)
4. [Transport internals](03_transport_internals.md)
5. [Requests, responses, events, and correlation](04_request_event_routing.md)
6. [MRTR, Tasks, notifications, and subscriptions](05_runtime_protocol_features.md)
7. [Event helper architecture](06_event_helper_architecture.md)
8. [Extension and API boundaries](07_extension_and_api_boundaries.md)
9. [Build, debugging, and contribution workflow](08_build_debugging_workflow.md)
10. [Expanding the client test suite](09_expanding_client_tests.md)

```mermaid
flowchart TD
    START["00 · Start here"] --> ARCH["01 · Architecture"]
    ARCH --> LIFE["02 · Lifecycle & concurrency"]
    ARCH --> TRANSPORT["03 · Transports"]
    LIFE --> ROUTING["04 · Request/event routing"]
    TRANSPORT --> ROUTING
    ROUTING --> RUNTIME["05 · MRTR, Tasks, notifications"]
    RUNTIME --> HELPERS["06 · Event helpers"]
    HELPERS --> EXT["07 · Extension boundaries"]
    EXT --> BUILD["08 · Build/debug workflow"]
    BUILD --> TESTS["09 · Expanding tests"]
```

---

## What belongs to the client layer?

The client layer turns public non-blocking calls into stateless MCP JSON-RPC
messages and turns inbound messages into application events.

It owns:

- immutable construction configuration;
- per-run transport and worker resources;
- request and JSON-RPC id correlation;
- request timeout and cancellation state;
- event classification and dispatch;
- inline MRTR retry orchestration;
- Tool schema data needed for HTTP `Mcp-Param-*` headers.

It does not own:

- application UI or model execution;
- server capability semantics;
- server-side Tasks;
- authentication policy;
- application state referenced by `void *userData`;
- custom extension result interpretation.

```mermaid
flowchart LR
    APP["Application"] --> API["MCPClient facade"]
    API --> IMPL["MCPClient::Impl"]
    IMPL --> META["RequestMetadata"]
    IMPL --> TRANSPORT["Client Transport"]
    TRANSPORT --> SERVER["MCP server"]
    SERVER --> TRANSPORT
    TRANSPORT --> IMPL
    IMPL --> EVENT["ClientEvent"]
    EVENT --> APP
```

---

## Repository map

| Path | Purpose |
| --- | --- |
| `libCppMcp/include/client/MCPClient.h` | Public event-driven client API. |
| `libCppMcp/include/client/helper/` | Optional public ClientEvent extraction helper namespaces. |
| `libCppMcp/include/common/helper/JsonHelper.h` | Shared serialized-object field access for client and server applications. |
| `libCppMcp/src/client/MCPClient.cpp` | PIMPL lifecycle, transport orchestration, event delivery, MRTR routing, and convenience methods. |
| `libCppMcp/private/client/RequestTracker.h` | Thread-safe request, wire-id, timeout, and pending-input state machine. |
| `libCppMcp/src/client/RequestTracker.cpp` | Request correlation and terminal-event transitions. |
| `libCppMcp/src/client/helper/` | Helper implementations. |
| `libCppMcp/src/common/helper/JsonHelper.cpp` | Shared JSON field-access implementation. |
| `libCppMcp/include/client/Transport/Transport.h` | Public custom client transport contract. |
| `libCppMcp/src/client/Transport/Transport.cpp` | Thread-safe message-handler PIMPL. |
| `libCppMcp/private/client/RequestMetadata.h` | Private immutable request metadata injector. |
| `libCppMcp/src/client/RequestMetadata.cpp` | Metadata injection implementation. |
| `libCppMcp/private/client/Transport/PocoClientTransport.h` | Private Streamable HTTP declaration. |
| `libCppMcp/src/client/Transport/PocoClientTransport.cpp` | HTTP POST, SSE, routing headers, cancellation. |
| `libCppMcp/private/client/Transport/StdioClientTransport.h` | Private stdio declaration. |
| `libCppMcp/src/client/Transport/StdioClientTransport.cpp` | Platform-neutral child-process framing and lifecycle. |
| `libCppMcp/private/common/Platform/ChildProcess.h` | Native child-process strategy contract. |
| `libCppMcp/src/common/Platform/ChildProcess*.cpp` | Windows, POSIX desktop, and AOSP process/pipe implementations. |
| `libCppMcp/private/common/ThreadPool.h` | Shared bounded worker pool used by each client run. |
| `tests/cpp/client_fixture/src/main.cpp` | C++ integration fixture exercising the client API. |
| `tests/python/test_mcp_client.py` | Runs the fixture over stdio and HTTP. |
| `tests/cpp/server_fixture/src/` | Surface-focused server fixtures that generate client events and edge cases. |

---

## Architectural invariants

Preserve these unless the public design intentionally changes.

### Public facade is a strict passthrough

`MCPClient` public methods forward once to `impl_`. Business logic belongs in
`MCPClient::Impl`.

```cpp
RequestHandle MCPClient::listTools(void *user_data,
                                   double timeout_seconds) {
  return impl_->listTools(user_data, timeout_seconds);
}
```

Do not add:

- facade null checks;
- argument rewriting in the facade;
- state outside `Impl`;
- `friend` access to bypass the boundary.

### Headers contain declarations only

All public and private header methods are declarations. Definitions, defaulted
special members, constants, and helper logic belong in `.cpp` files.

### One immutable callback

The event callback is supplied in `ClientCreateInfo`, moved into `Impl`, and
never replaced. This removes a callback-replacement race.

### Public calls do not block on server responses

They may allocate, lock briefly, and enqueue work. They must not wait for
network responses, MRTR input, Task completion, or application callbacks.

### One terminal event per accepted request

Every nonzero `RequestHandle` ends as exactly one of:

- `RequestCompleted`;
- `RequestFailed`;
- `RequestTimedOut`;
- `RequestCancelled`;
- `Discovery`.

### Stop is a callback quiescence boundary

No callback from the stopped run may execute after `stop()` returns.

### Handles are lifetime-unique

Request and input handles remain monotonic across restart. Stale handles cannot
refer to later-run work.

---

## Protocol assumptions

The target protocol is MCP 2026-07-28:

- every request carries request `_meta`;
- protocol version and client capabilities are per request;
- there is no initialization session;
- HTTP is stateless POST-only;
- an HTTP response may be JSON or request-scoped SSE;
- MRTR uses `input_required` plus a retry;
- Tasks are an extension;
- subscriptions use a long-lived request and explicit subscription id.

Before changing protocol shapes, check the local specification checkout:

```text
~/develop/modelcontextprotocol
```

Do not infer the current schema from older tests or documentation.

Before changing platform code, run the appropriate command from
`docs/platforms.md`. Keep native APIs inside `private/common/Platform`; do not
spread `_WIN32`, Android, or POSIX branches through protocol code.

---

## Namespace and folder policy

- public/private client declarations: `CppMcpClient`;
- shared protocol helpers: `CppMcp`;
- server declarations: `CppMcpServer`.

Client implementation files belong under:

```text
libCppMcp/src/client/
```

The source filename should match its main class or subsystem, for example:

```text
MCPClient.h  <->  MCPClient.cpp
Transport.h  <->  Transport.cpp
```

---

## Before editing

Use this decision table.

| Change | Read next |
| --- | --- |
| Public method/event/configuration | Architecture, request/event routing, API boundaries |
| Start/stop/restart or worker behavior | Lifecycle and concurrency |
| HTTP/SSE/header behavior | Transport internals |
| Stdio process/framing behavior | Transport internals |
| Callback classification/correlation | Request/event routing |
| MRTR/custom request behavior | Runtime protocol features |
| Tasks or subscription behavior | Runtime protocol features |
| New extension point | Extension and API boundaries |
| Test fixture changes | Expanding client tests |

---

## Minimum verification

For a focused client change:

```bash
./build.sh --release-only host
python3 -m pytest -q tests/python/test_mcp_client.py
```

Before finishing:

```bash
./check_style.sh
./build.sh
python3 -m pytest -q tests/python
git diff --check
```

If docs or examples changed:

```bash
cmake -S . -B build/docs \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/docs --target console_client --parallel 8
```

---

## Start with architecture

Continue to [Client Architecture](01_client_architecture.md).
