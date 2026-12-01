# Client Build, Debugging, and Contribution Workflow

Client changes often involve concurrency and two transports. A successful
compile is not enough. This chapter provides the practical iteration and finish
workflow.

---

## 1. Fast iteration loop

Build client fixture:

```bash
./build.sh --release-only host
```

Run focused tests:

```bash
python3 -m pytest -q tests/python/test_mcp_client.py
```

This runs stdio and HTTP.

For one:

```bash
python3 -m pytest -q \
  tests/python/test_mcp_client.py::test_stdio_client_suite_test_mcp_server
```

---

## 2. Build graph

Client target is part of `CppMcp` static library.

```mermaid
flowchart LR
    HEADER["include/client"] --> LIB["CppMcp"]
    PRIVATE["private/client"] --> LIB
    SOURCE["src/client"] --> LIB
    LIB --> FIXTURE["mcp_test_client"]
    LIB --> EXAMPLE["console_client"]
    FIXTURE --> PYTEST["test_mcp_client.py"]
```

Changing public header rebuilds all client consumers.

Changing private transport header rebuilds library only plus linked targets.

---

## 3. Strict style gate

```bash
./check_style.sh
```

LLVM tool discovery and optional installation live in
`scripts/clang_tools.sh`; this command remains focused on project enforcement.

Use the matching fixer before manually addressing diagnostics:

```bash
./scripts/format.sh
```

It applies clang-format and available clang-tidy fix-its, then runs
`check_style.sh`. It does not suppress diagnostics that require architectural
or semantic changes.

It checks:

- clang-format Google style;
- clang-tidy;
- naming including trailing underscores;
- declaration-only headers;
- PIMPL classes;
- all first-party C++ including server and client examples.

Client code must not introduce header definitions.

Use named callables instead of long lambdas, especially for asynchronous tasks.

---

## 4. Full build

```bash
./build.sh
```

Builds:

- Release and Debug packages for macOS, Linux, Windows, and AOSP;
- every portable fixture and tutorial executable for each target;
- the POSIX bash reference server for macOS/Linux;
- clean downstream package-consumer builds for every target.

Set `NATIVE_OUT` as documented in the user build guide, then inspect:

```text
${NATIVE_OUT}/include/CppMcp/client/
${NATIVE_OUT}/bin/mcp_test_client
${NATIVE_OUT}/lib/libCppMcp.a
${NATIVE_OUT}/lib/cmake/CppMcp/
${NATIVE_OUT}/share/licenses/CppMcp/LICENSE
${NATIVE_OUT}/share/doc/CppMcp/CONTRIBUTOR
${NATIVE_OUT}/share/doc/CppMcp/THIRD_PARTY_NOTICES.md
```

No private client header should be packaged. `build.sh` runs
`scripts/check_package.sh` to prove a clean downstream project can consume
`CppMcp::CppMcp` through `find_package`.

For native process/stdin changes, use the default `./build.sh` matrix described
in `docs/platforms.md`. The child-process strategy has separate Windows, POSIX
desktop, and AOSP implementations; a host-only build does not compile every
strategy.

The default `build.sh` run generates the Doxygen HTML reference. Use
`./build.sh --component docs` when only code comments or documentation changed.
It deletes and regenerates both `docs/doxygen/user/` (public headers only) and
`docs/doxygen/contributor/` (all first-party library, implementation, example,
and test sources). Public Doxygen warnings are errors.

---

## 5. Example build

```bash
cmake -S . -B build/docs \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCPPMCP_BUILD_PROFILE=examples

cmake --build build/docs --target console_client --parallel 8
```

Run against fixture stdio:

```bash
./build/docs/client_console/console_client \
  --stdio \
  "${NATIVE_OUT}/bin/mcp_test_server" \
  --stdio
```

Run HTTP:

```bash
"${NATIVE_OUT}/bin/mcp_test_server" --http --port 8080
```

then:

```bash
./build/docs/client_console/console_client \
  --http \
  http://127.0.0.1:8080/mcp
```

---

## 6. Direct fixture execution

Stdio:

```bash
"${NATIVE_OUT}/bin/mcp_test_client" \
  --stdio \
  --server-bin "${NATIVE_OUT}/bin/mcp_test_server" \
  --suite testMcpServer
```

HTTP:

```bash
"${NATIVE_OUT}/bin/mcp_test_client" \
  --http \
  --url http://127.0.0.1:8080/mcp \
  --suite testMcpServer
```

Fixture prints JSON summary. On failure it prints reason to stderr and exits
nonzero.

---

## 7. Debugging by event type

### Handle zero

Check:

- was `start()` called?
- is stop in progress?
- generic method empty?

### RequestFailed

Inspect `event.data_jsonval` or use `ClientEventHelper`:

- complete JSON-RPC response with `error`;
- local object with `message`.

### TransportError

Check:

- transport startup;
- malformed inbound object;
- unsupported direct server-initiated request;
- outgoing notification send.

### RequestTimedOut

Check:

- effective default/per-call timeout;
- server response latency;
- MRTR input callback not answered;
- transport worker blocked.

### RequestCancelled

Check:

- explicit cancel;
- stop;
- expected race with completion.

### Missing correlation

Progress:

- original params have `_meta.progressToken`;
- token type/value match.

Subscription:

- acknowledgement/notification has subscription id in params `_meta`;
- request id mapping still retained.

---

## 8. Debugging HTTP

Common symptoms:

| Symptom | Inspect |
| --- | --- |
| Server rejects 400 HeaderMismatch | body method/version/name/params vs headers |
| Tool params absent in headers | tools/list schema cache, x-mcp-header, Tool name |
| SSE response hangs | server closes? stop aborts? POCO hard timeout? |
| Stop blocks | active session abort, worker join, server response |
| Cancellation false | id mapping in sessions_by_id, session already gone |
| Wrong path | URL pathAndQuery |

Useful files:

```text
src/client/Transport/PocoClientTransport.cpp
private/common/MCPHttpHeaders.h
src/common/MCPHttpHeaders.cpp
```

Run server spec header tests too when shared helper changes.

---

## 9. Debugging stdio

Common symptoms:

| Symptom | Inspect |
| --- | --- |
| No response | child command, stdin fd, newline framing |
| Parse failures | server polluted stdout with logs |
| Child hangs on stop | native `ChildProcess::stop`, output drain, reader join |
| Deadlock on stderr | drain thread running |
| Restart failure | descriptors/pid/threads reset |
| Broken pipe | server exited; send closes stdin fd |

Run server command manually. Protocol stdout must contain JSON only; diagnostics
belong on stderr.

---

## 10. Debugging lifecycle

Instrument or inspect:

- lifecycle state transitions;
- run generation;
- request map size;
- id map size;
- input map size;
- callback pending count;
- active HTTP sessions;
- stdio pid/fds/thread joinability.

Avoid logging to stdout in fixture/server stdio path.

Potential deadlock review:

1. list locks held at each blocking call;
2. verify lifecycle -> state order;
3. verify callback never under internal lock;
4. verify stop does not hold lifecycle mutex during joins;
5. verify transport stop does not invoke attached handler;
6. verify callback does not call blocking `start()`/`stop()` lifecycle methods.

---

## 11. Sanitizers and debug tools

The normal Debug build provides assertions/debug symbols.

When toolchain supports, configure separate sanitizer build:

```bash
cmake -S . -B build/asan \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"

cmake --build build/asan --target mcp_test_client mcp_test_server --parallel 8
```

Thread sanitizer can help races but may conflict with some dependencies and is
much slower. Use targeted fixture.

Do not treat sanitizer environment limitations as protocol defects without
reproducing normally.

---

## 12. Source-history tools

When intent unclear:

```bash
git log --oneline -- libCppMcp/src/client/MCPClient.cpp
git blame libCppMcp/src/client/MCPClient.cpp
```

Use history to understand why the current architecture is shaped the way it is
— the event model, restart semantics, and PIMPL boundaries — before changing
it. Do not reintroduce layers or APIs that no longer exist merely because
history contains them.

---

## 13. Full test suite

```bash
python3 -m pytest -q tests/python
```

Client changes can affect:

- server spec harness assumptions;
- shared MRTR sanitization;
- shared header encoding;
- schema compliance;
- example build.

Always run full suite for shared/common or public API changes.

---

## 14. Documentation checks

Relative links:

```bash
python3 - <<'PY'
from pathlib import Path
import re

for path in [Path("README.md"), *Path("docs").rglob("*.md")]:
    text = path.read_text()
    # Use repository's established fence-aware checker when available.
PY
```

At minimum verify:

- client user index;
- client contributor index;
- README index;
- example links;
- filenames after moves.

Compile docs example.

---

## 15. Public header review

For `MCPClient.h` / `Transport.h`:

- every enum/member/method Doxygen;
- params/returns/throws;
- ownership/lifetime/threading;
- no implementation;
- no private includes;
- no unnecessary aliases;
- no mutable setter for construction-only state;
- exact PIMPL passthrough.

Inspect packaged header:

```bash
diff -u \
  libCppMcp/include/client/MCPClient.h \
  "${NATIVE_OUT}/include/CppMcp/client/MCPClient.h"
```

---

## 16. Finish checklist

1. Focused build.
2. Focused client tests stdio + HTTP.
3. Example build if relevant.
4. `./check_style.sh`.
5. Release and Debug platform matrix with `./build.sh`.
6. `./build.sh --component docs` when only Doxygen output needs regeneration.
7. Full pytest.
8. Relative links.
9. `git diff --check`.
10. Stale API/name search.
11. Review diff for unrelated changes.

---

Continue to [Expanding the Client Test Suite](09_expanding_client_tests.md).
