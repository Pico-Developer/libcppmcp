# Chapter 11 — Building and Testing

This chapter turns the tutorial code into a repeatable build and test workflow.

You will learn how to:

- build the repository;
- build the tutorial console client;
- link `libCppMcp` into another CMake project;
- run against stdio and HTTP servers;
- use the fixture client tests;
- validate style and public headers.

---

## 1. Build the repository

From the repository root:

```bash
./build.sh
```

This is the complete macOS/Linux host workflow. For Windows and AOSP commands,
cross-target dependency builds, and package requirements, read the
[Platform Build Guide](../../platforms.md).

By default this builds every supported platform in Release and Debug. Build
only the native host when you are iterating:

```bash
./build.sh host
```

Set the native Release prefix used by the examples below:

```bash
case "$(uname -s)" in
  Darwin) NATIVE_OUT="out/macos/$(uname -m | sed 's/x86_64/x64/')/release" ;;
  Linux)  NATIVE_OUT="out/linux/$(uname -m | sed -e 's/x86_64/x64/' -e 's/aarch64/arm64/')/release" ;;
esac
```

The full default build performs:

```mermaid
flowchart LR
    Style["clang-format + clang-tidy"] --> Release["Release build"]
    Release --> Debug["Debug build"]
    Debug --> Package["Package out/"]
```

Important client artifacts:

| Artifact | Purpose |
| --- | --- |
| `${NATIVE_OUT}/include/CppMcp/client/MCPClient.h` | Installed public client API |
| `${NATIVE_OUT}/include/CppMcp/client/Transport/Transport.h` | Installed custom transport API |
| `${NATIVE_OUT}/lib/libCppMcp.a` | Native Release static library |
| `${NATIVE_OUT}/lib/cmake/CppMcp/` | Native Release CMake package configuration |
| `${NATIVE_OUT}/bin/mcp_test_client` | End-to-end client fixture |
| `${NATIVE_OUT}/bin/mcp_test_server` | Broad server fixture |
| `${NATIVE_OUT}/share/licenses/CppMcp/LICENSE` | Installed Apache 2.0 license |
| `${NATIVE_OUT}/share/doc/CppMcp/CONTRIBUTOR` | Installed contributor record |
| `${NATIVE_OUT}/share/doc/CppMcp/THIRD_PARTY_NOTICES.md` | Dependency attribution |
| `${NATIVE_OUT}/share/licenses/CppMcp/third_party/jsoncons/LICENSE` | License attribution for private implementation headers compiled into the library |

Only headers under `libCppMcp/include` are public and packaged.

---

## 2. Generate the API reference

The default `all` build generates Doxygen HTML. Regenerate only the API
references with:

```bash
./build.sh --component docs
```

The script treats missing or malformed public Doxygen as an error, deletes both
previous output trees, and writes:

```text
docs/doxygen/user/index.html
docs/doxygen/contributor/index.html
```

Open `docs/doxygen/user/index.html` for the public client, server, transport,
event, and helper API reference. It is generated only from
`libCppMcp/include/`. The contributor reference additionally includes private
headers and documented symbols/files from implementations, examples, and
tests. It intentionally omits token-linked verbatim source-browser pages,
which can create incorrect links between unrelated same-named identifiers. If
Doxygen is unavailable, an interactive run offers to install it. For
unattended installation, run
`./build.sh --install-missing --component docs`.

---

## 3. Build the tutorial examples

Server and client examples are optional:

```bash
cmake -S . -B build/docs \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCPPMCP_BUILD_PROFILE=examples

cmake --build build/docs --parallel 8
```

This builds:

- `notes_server`, the server tutorial example;
- `console_client`, the client tutorial example with no application JSON
  library;
- `math3d_server`, the Task and binary-Resource example;
- `math3d_client`, the matching asynchronous verifier using POCO JSON as its
  application-owned JSON implementation.

The console-client source is:

```text
examples/console/client/src/main.cpp
```

Chapter 12 walks through it. Chapter 13 then shows the larger Math3D client.

---

## 4. Run the tutorial pair over stdio

The client can launch the server:

```bash
./build/docs/client_console/console_client \
  --stdio \
  ./build/docs/server_notes/notes_server \
  --stdio
```

Argument meaning:

```text
console_client --stdio <server executable> <server arguments...>
```

The client:

1. starts the child;
2. sends discovery;
3. lists Tools when advertised;
4. prints results;
5. stops and reaps the child.

---

## 5. Run over HTTP

Terminal 1:

```bash
./build/docs/server_notes/notes_server --http --port 8080
```

Terminal 2:

```bash
./build/docs/client_console/console_client \
  --http \
  http://127.0.0.1:8080/mcp
```

This exercises Streamable HTTP routing headers and JSON/SSE response handling.

---

## 6. Link from your own CMake project

While developing beside this repository:

```cmake
cmake_minimum_required(VERSION 3.15)
project(my_mcp_client)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(
    path/to/mymcp/libCppMcp
    ${CMAKE_BINARY_DIR}/libCppMcp
)

add_executable(my_client
    src/main.cpp
)

target_link_libraries(my_client PRIVATE CppMcp)
```

Then:

```cpp
#include "client/MCPClient.h"
```

The `CppMcp` target publishes its include path and linked dependencies.

---

## 7. Link the packaged static library

Use the installed package rather than manually reproducing static-library
dependencies:

```cmake
find_package(CppMcp 1.0 CONFIG REQUIRED)

add_executable(my_client src/main.cpp)
target_link_libraries(my_client PRIVATE CppMcp::CppMcp)
```

Configure with:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/absolute/path/to/mymcp/out
```

The imported target carries the public headers, C++17 requirement, POCO, and
OpenSSL dependencies. It does not require jsoncons. `build.sh` runs a clean
downstream package consumer build to verify this contract.

---

## 8. Run focused client tests

```bash
python3 -m pytest -q tests/python/test_mcp_client.py
```

The C++ fixture runs against both:

- stdio;
- Streamable HTTP.

It covers:

- discovery and convenience methods;
- request correlation and `void* userData`;
- concurrent requests/callbacks;
- progress and notifications;
- subscription acknowledgement and cancellation;
- sampling, elicitation, roots, and `CustomRequest`;
- malformed custom input rejection;
- timeouts and cancellation;
- stop/start restart with active I/O, pending MRTR, and subscriptions.

---

## 9. Run the complete suite

```bash
python3 -m pytest -q tests/python
```

This also runs server, schema, auth, task, and example coverage.

The schema suite expects the local MCP specification checkout by default:

```text
~/develop/modelcontextprotocol
```

Override it when necessary:

```bash
MCP_SPEC_ROOT=/path/to/modelcontextprotocol \
  python3 -m pytest -q tests/python/test_mcp_schema_compliance.py
```

---

## 10. Run the strict style gate

```bash
./check_style.sh
```

It checks:

- Google-style clang-format;
- clang-tidy convention rules;
- trailing underscores on private/protected data;
- declaration-only public and private headers;
- PIMPL structure requirements.

`build.sh` runs this gate first unless explicitly skipped for a local iteration.

If the gate fails, apply available automatic fixes and retry:

```bash
./scripts/format.sh
./build.sh
```

`scripts/format.sh` runs clang-format in place, applies clang-tidy fix-its where LLVM
provides them, reformats the result, and reruns the strict gate. Some
diagnostics have no safe automatic fix; edit those manually using the reported
file and line.

Do not finish a public-header change without this check.

---

## 11. Validate public packaging

After building:

```bash
find "${NATIVE_OUT}/include/CppMcp/client" -type f -name '*.h' -print
```

The installed client tree should contain:

```text
${NATIVE_OUT}/include/CppMcp/client/ClientEvent.h
${NATIVE_OUT}/include/CppMcp/client/MCPClient.h
${NATIVE_OUT}/include/CppMcp/client/Transport/Transport.h
${NATIVE_OUT}/include/CppMcp/client/helper/*.h
```

Shared public protocol models and `common/helper/JsonHelper.h` are installed
beside that tree under `${NATIVE_OUT}/include/CppMcp/common/`.

Check that:

- no private headers leaked into the native package's `include` directory;
- every public symbol has Doxygen documentation;
- no method implementation appears in a header;
- documentation uses the packaged API names.

---

## 12. Debug the fixture directly

Stdio:

```bash
"${NATIVE_OUT}/bin/mcp_test_client" \
  --stdio \
  --server-bin "${NATIVE_OUT}/bin/mcp_test_server" \
  --suite testMcpServer
```

HTTP requires starting the fixture server separately:

```bash
"${NATIVE_OUT}/bin/mcp_test_server" --http --port 8080
```

Then:

```bash
"${NATIVE_OUT}/bin/mcp_test_client" \
  --http \
  --url http://127.0.0.1:8080/mcp \
  --suite testMcpServer
```

The fixture prints one JSON summary on stdout and diagnostics on stderr.

---

## 13. Open Inspector for your own server

Use the guided launcher when you want to explore an MCP server manually:

```bash
./scripts/start_inspector.sh
```

Choose **stdio** when Inspector should start a local server executable. The
script asks for the executable, then reads each argument separately so paths and
arguments containing spaces remain intact. You may also provide a working
directory and environment entries such as `LOG_LEVEL=debug`.

Choose **HTTP** for an already-running Streamable HTTP server. Enter the full
MCP endpoint, for example `http://127.0.0.1:3000/mcp`, followed by optional
headers such as:

```text
Authorization: Bearer your-token
```

Those headers configure Inspector, not `CppMcpClient::MCPClient`. The current
built-in client HTTP transport has no bearer-token or arbitrary-header field.
Use a custom client transport for an authenticated HTTP application; see
[Chapter 09](09_lifecycle_and_transports.md#authentication-headers).

Inspector cannot attach to an already-running stdio process because stdio is
the child process's private stdin/stdout connection. In stdio mode it therefore
starts a new process; in HTTP mode it connects to the server that is already
listening.

The launcher pins MCP `protocolEra` to `modern`, protects its temporary
configuration with user-only permissions, and deletes it when Inspector exits.
It selects free Web UI and sandbox ports for every launch, so stale Inspector
instances on the default `6274`/`6277` ports do not block a new session. Pass
`--yes` to approve installing the pinned Inspector version when missing, or
`--no-open-browser` to keep the browser closed and print the launch output.

---

## 14. Common build and runtime failures

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| Missing POCO CMake target | POCO development package absent | Install POCO Net/NetSSL/Crypto/Foundation; add POCO JSON when building `math3d_client` |
| Request handle is zero | Client not started or stopping | Call `start()` and wait for `Started` when needed |
| HTTP connection refused | Server not running or wrong URL/port | Start server and verify `/mcp` URL |
| Stdio child exits immediately | Wrong executable or arguments | Run command manually and inspect stderr |
| No callbacks | `eventCallback` empty or app exited | Install callback and keep event loop alive |
| Callback data race | Shared state unsynchronized | Add mutex/atomic/application queue |
| Restart fails with custom transport | Transport retained old I/O state | Implement fresh `start()` after quiescent `stop()` |

---

## 15. Finish checklist

Before shipping a client change:

1. build the focused target;
2. run `tests/python/test_mcp_client.py`;
3. run `./check_style.sh`;
4. build the Release and Debug platform matrix;
5. run `python3 -m pytest -q tests/python`;
6. compile examples with `CPPMCP_BUILD_PROFILE=examples`;
7. run `./build.sh --component docs` when only API documentation changed;
8. run `git diff --check`;
9. scan public headers and client docs for stale API names.

---

## Checkpoint

You now know how to build, link, run, debug, style-check, package, and test the
client.

Next: [Chapter 12 — The Complete Console Client](12_complete_console_client.md).
