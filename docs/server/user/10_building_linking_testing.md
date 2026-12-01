# Chapter 10 — Building, Linking, and Testing

You have written a server; now let's compile it, link it into a project, run it,
and test it. This chapter is practical and command-heavy. Keep it open as a
checklist.

---

## 1. The build at a glance

```mermaid
flowchart LR
    Src["Your .cpp + libCppMcp"] --> CMake["CMake configure"]
    CMake --> Build["cmake --build"]
    Build --> Lib["libCppMcp.a<br/>(static library)"]
    Build --> Exe["your server binary"]
    Exe --> Run["run over stdio or HTTP"]
    Run --> Test["test with pytest / Inspector"]
```

`libCppMcp` builds as a **static library** (`libCppMcp.a`) plus public headers.
Your server links the library and includes those headers.

---

## 2. Build the whole repository

From the repository root, the convenience script defaults to everything:
Release and Debug packages for all supported platforms, fixtures/tests,
examples, package validation, and both Doxygen references:

```bash
./build.sh
```

If the build stops at the style gate, apply available automatic fixes and
retry:

```bash
./scripts/format.sh
./build.sh
```

The fixer runs clang-format, applies clang-tidy fix-its where available, and
then invokes `check_style.sh`. Diagnostics that remain need a manual code
change.

Build only one component when needed:

```bash
./build.sh --component library
./build.sh --component examples --release-only host
./build.sh --component docs
```

The style gate follows the selected component. An examples-only build checks
the library and examples, not the test fixtures; a library-only build checks
only library C++.

Select one or more platforms for `all`, `library`, or `examples`:

```bash
./build.sh host
./build.sh linux windows
./build.sh --release-only aosp
```

See the [Platform Build Guide](../../platforms.md) for architectures,
cross-compilers, and installation prompts.

For the runnable examples below, set the native Release prefix:

```bash
case "$(uname -s)" in
  Darwin) NATIVE_OUT="out/macos/$(uname -m | sed 's/x86_64/x64/')/release" ;;
  Linux)  NATIVE_OUT="out/linux/$(uname -m | sed -e 's/x86_64/x64/' -e 's/aarch64/arm64/')/release" ;;
esac
```

That produces, among other things:

| Artifact | What it is |
| --- | --- |
| `${NATIVE_OUT}/lib/libCppMcp.a` | the installed native Release static library |
| `${NATIVE_OUT}/include/CppMcp/` | installed public headers |
| `${NATIVE_OUT}/lib/cmake/CppMcp/` | relocatable CMake package configuration |
| `${NATIVE_OUT}/bin/mcp_bash_server` | a reference server you can poke at |
| `${NATIVE_OUT}/share/licenses/CppMcp/LICENSE` | installed Apache 2.0 license |
| `${NATIVE_OUT}/share/doc/CppMcp/CONTRIBUTOR` | installed contributor record |
| `${NATIVE_OUT}/share/doc/CppMcp/THIRD_PARTY_NOTICES.md` | dependency attribution |
| `${NATIVE_OUT}/share/licenses/CppMcp/third_party/jsoncons/LICENSE` | license attribution for private implementation headers compiled into the library |

Only headers under `libCppMcp/include` are public. Anything under
`libCppMcp/private` is internal and not packaged.

---

## 3. Generate the API reference

The default build already generates Doxygen HTML. To regenerate only the API
references:

```bash
./build.sh --component docs
```

This runs the dedicated generator, deletes both generated output trees so stale
files cannot survive, checks public headers with Doxygen warnings treated as
errors, and writes:

```text
docs/doxygen/user/index.html
docs/doxygen/contributor/index.html
```

As a library user, open `docs/doxygen/user/index.html`. It is generated only
from `libCppMcp/include/`, so private implementation details do not leak into
the public reference. The contributor output additionally contains every
first-party C++ library, private implementation, example, and test source. The
generated files are intended to be committed so a documentation checkout
contains both references.

If Doxygen is missing, an interactive run offers to install it. In a
non-interactive environment:

```bash
./build.sh --install-missing --component docs
```

---

## 4. Build just the example server from this guide

The notes server lives in
[`examples/notes/server/`](../../../examples/notes/server/).
The root CMake profile defaults to `all`, which includes fixtures and every
example. Use the `examples` profile when you want examples without fixture
targets, then build only `notes_server`:

```bash
cmake -S . -B build/release -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/release --target notes_server --parallel 8
```

The binary lands at `build/release/server_notes/notes_server`. Every code snippet
in Chapters 02–07 comes from this target, and it is compiled as part of the
project, so the guide's code always matches code that builds.

---

## 5. Link `libCppMcp` into your own project

Two situations:

**A. Your project is built alongside this repo (recommended while learning).**
Add the library as a subdirectory and link the `CppMcp` target. It publishes its
include paths and dependencies, so you do not list them yourself:

```cmake
if(NOT TARGET CppMcp)
  add_subdirectory(path/to/libCppMcp libCppMcp-build)
endif()

add_executable(my_server src/main.cpp)
target_link_libraries(my_server PRIVATE CppMcp)
```

**B. Your project consumes the installed `out/` package.** Let CMake import the
library and its transitive dependencies:

```cmake
find_package(CppMcp 1.0 CONFIG REQUIRED)

add_executable(my_server src/main.cpp)
target_link_libraries(my_server PRIVATE CppMcp::CppMcp)
```

Configure with:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/absolute/path/to/mymcp/out
```

The exported target supplies the C++17 requirement, include directory, POCO,
and OpenSSL dependencies. It does not require jsoncons.

---

## 6. Run the server

Over stdio (the server reads stdin, writes stdout):

```bash
./build/release/server_notes/notes_server --stdio
```

Over Streamable HTTP:

```bash
./build/release/server_notes/notes_server --http --port 8080
```

When embedding the server in a larger process, run `start()` on the server
thread and call `server.stop()` from the owner/control thread. `stop()` unblocks
`start()`, closes subscriptions, and waits for admitted request/task work. A
server instance is single-run; construct a new instance to start again.

> **The stdio golden rule:** stdout carries MCP messages only. Never `printf`
> debug text to stdout in stdio mode — it corrupts the protocol. Send logs to
> stderr. The library already follows this rule.

---

## 7. Talk to it by hand

The quickest smoke test is to pipe JSON-RPC lines in and read the replies. Here we
discover, add a note, then list resources (each request on its own line, each
carrying `_meta`):

```bash
printf '%s\n' \
'{"jsonrpc":"2.0","id":"1","method":"server/discover","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientInfo":{"name":"demo","version":"1"},"io.modelcontextprotocol/clientCapabilities":{}}}}' \
'{"jsonrpc":"2.0","id":"2","method":"tools/call","params":{"name":"add_note","arguments":{"title":"Groceries","body":"milk"},"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientInfo":{"name":"demo","version":"1"},"io.modelcontextprotocol/clientCapabilities":{}}}}' \
'{"jsonrpc":"2.0","id":"3","method":"resources/list","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientInfo":{"name":"demo","version":"1"},"io.modelcontextprotocol/clientCapabilities":{}}}}' \
| ./build/release/server_notes/notes_server --stdio
```

You will see the discover result, then `{"id":"note-1"}`, then a resource list
containing `note://note-1`.

---

## 8. Automated tests and the MCP Inspector

The repository ships a Python test suite that drives real servers:

```bash
python3 -m pytest -q tests/python
```

The schema-compliance suite uses the canonical MCP 2026-07-28 schema from a
local `modelcontextprotocol` checkout:

```bash
MCP_SPEC_ROOT=~/develop/modelcontextprotocol \
  python3 -m pytest -q tests/python/test_mcp_schema_compliance.py
```

`./build.sh` creates `${NATIVE_OUT}/bin/mcp_schema_validator`, which compiles named
definitions from `schema/2026-07-28/schema.json` with Draft 2020-12 support. The
tests validate real request/response traffic, all canonical examples, MRTR
request/response unions, and known bug regressions. If your checkout or
validator lives elsewhere, set `MCP_SPEC_ROOT` or
`MCP_SCHEMA_VALIDATOR_BIN`.

The native fixture executables are also registered with CTest:

```bash
ctest --test-dir build/targets/<platform>-<arch>-release \
  --output-on-failure
```

The **MCP Inspector** is an official interactive tool. Point it at a server to
click through tools, resources, and prompts in a browser. The repository's
guided runner finds an existing Inspector first and asks before downloading
one:

```bash
./test.sh --mode inspector --inspector-transport stdio \
  --inspector-run interactive
```

Inspector mode requires Node.js 22.19 or newer and the tested
`@modelcontextprotocol/inspector@2.0.0` release. The search checks
`MCP_INSPECTOR_BIN`, `PATH`, project and user installs, and an existing npm
cache. Older Inspector versions are ignored because they use the removed
`initialize` handshake. If a compatible Inspector is missing:

- an interactive terminal asks whether it may download the package;
- `--yes` or `--auto-accept` approves the download without prompting;
- a non-interactive run without approval fails and makes no network request.

The approved installation lives under the user's cache, not in the source
tree. To use a specific Inspector build, set `MCP_INSPECTOR_BIN` to an
Inspector 2.0.0 executable. The resolver rejects any other package version.

Run the external CLI smoke tests instead of the browser walkthrough with:

```bash
./test.sh --mode inspector --inspector-transport all \
  --inspector-run automated
```

The test runner creates a temporary read-only Inspector configuration with
`protocolEra: "modern"`. This tells Inspector to call `server/discover` and
include the MCP 2026-07-28 request `_meta` envelope. A connection or protocol
failure fails the smoke test; it is never reported as a successful skip.

---

## 9. Common failures and fixes

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| CMake cannot find POCO | POCO dev package missing | install `poco` / `libpoco-dev` |
| CMake cannot find OpenSSL | OpenSSL development package missing | install `openssl@3` / `libssl-dev` |
| First source configure fails fetching `jsoncons` | no network and no preexisting build target/cache | provide a `jsoncons::jsoncons` build target or allow the pinned download; installed-package consumers do not need it |
| Client sees "invalid JSON" over stdio | server printed logs to stdout | send diagnostics to stderr only |
| Request fails: "params._meta must match..." | required request metadata is missing or malformed | include string `protocolVersion` and object `clientCapabilities`; `clientInfo` is optional but must have string `name` and `version` when present |
| HTTP request fails: header mismatch | routing headers disagree with the JSON body | make `Mcp-Method`/`Mcp-Name` match the body |

---

## 10. Where we are

You can build, link, run, and test the server. Next,
[Chapter 11 — The Complete Notes Server](11_complete_notes_server.md), shows the
whole program assembled so you can see how every piece connects. Chapters 12
through 15 then cover the 3D math example, optional server helpers, custom
extension methods, and server caching/pagination behavior.
