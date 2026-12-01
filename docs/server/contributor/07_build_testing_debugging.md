# Build, Testing, Debugging, Examples, and Contribution Workflow

## Beginner orientation — MCP, the spec, and safe changes

Because MCP is a wire protocol, small code changes can break clients even when
the C++ still builds. The 2026-07-28 stateless spec also has many cross-cutting
rules: no JSON-RPC batches, per-request `_meta`, explicit task/subscription ids,
and transport-specific HTTP headers. The safest workflow is build, targeted
tests, full relevant tests, docs/link checks, and whitespace checks.

- **Why this document matters:** contributors need a repeatable way to prove a
  protocol/library change is safe.
- **What this document covers:** build outputs, pytest suites, fixture servers,
  debugging by failure layer, examples, docs, invariants, and finish checks.
- **How to use it:** keep it open while developing and run the checklist before
  summarizing or committing a change.

This tutorial explains the practical workflow for modifying the MCP server
library: building, running tests, debugging failures, updating examples,
checking docs, and preparing safe changes.

If you need to add new fixture behavior or write new pytest coverage, read
[Expanding the `libCppMcp` Test Suite](08_expanding_test_suite.md) after this
workflow overview.

---

## Chapter 1 — Build outputs

Build from the repository root:

```bash
./build.sh
```

The build creates Release and Debug packages for every supported target under
`out/<platform>/<architecture>/<configuration>/`.

Each prefix includes:

- `bin/mcp_test_server`
- `bin/mcp_test_client`
- `bin/mcp_schema_validator`
- `bin/notes_server`
- `bin/console_client`
- `bin/math3d_server`
- `bin/math3d_client`
- `bin/mcpfolder/praveen.jpeg`
- `lib/libCppMcp.a`
- `include/CppMcp/`
- `lib/cmake/CppMcp/`
- licensing and notice files under `share/`

macOS/Linux packages also include `bin/mcp_bash_server`.

If public headers change, inspect the native package's `include` directory to
ensure packaging still exposes the intended API. `build.sh` also runs
`scripts/check_package.sh`, which configures, builds, links, and executes a
clean downstream `find_package(CppMcp)` consumer.

LLVM tool discovery and optional installation are isolated in
`scripts/clang_tools.sh`; `check_style.sh` owns the enforcement pipeline.

If that gate fails, run `./scripts/format.sh` to apply clang-format and available
clang-tidy fix-its before making any remaining manual changes. The script
finishes by running the strict style gate again.

The default `build.sh` invocation is the complete cross-platform matrix plus
tests, examples, package validation, and Doxygen. Use `--component library`,
`--component examples`, or `--component docs` for narrower work. Validate
platform code with the commands in `docs/platforms.md`. Every package includes
HTTP, OAuth/JWT, and request-state cryptography. Native desktop builds use
system POCO/OpenSSL packages; cross builds use pinned, checksum-verified static
target dependencies.

To regenerate only Doxygen after changing code comments, run:

```bash
./build.sh --component docs
```

The generator deletes both output trees before rebuilding:

- `docs/doxygen/user/` contains only the public headers and fails on
  undocumented members, missing parameter/return documentation, or malformed
  Doxygen;
- `docs/doxygen/contributor/` contains all first-party C++ library, private
  implementation, example, and test sources with source browsing and
  cross-references.

---

## Chapter 2 — Test suites

The main server-related pytest suites are:

```bash
python3 -m pytest -q \
  tests/python/test_test_mcp_server.py \
  tests/python/test_mcp_schema_compliance.py \
  tests/python/test_mcp_protocol_meta.py \
  tests/python/test_mcp_surfaces.py \
  tests/python/test_mcp_mrtr_tasks.py \
  tests/python/test_mcp_security_limits.py \
  tests/python/test_bash_shell_mcp_server.py \
  tests/python/test_mcp_client.py
```

What they cover:

- `test_test_mcp_server.py`: fixture server integration and helper harness.
- `test_mcp_schema_compliance.py`: real traffic and all canonical examples
  validated against the local MCP 2026-07-28 Draft 2020-12 JSON Schema.
- the focused `test_mcp_protocol_meta.py`, `test_mcp_surfaces.py`,
  `test_mcp_mrtr_tasks.py`, and `test_mcp_security_limits.py` suites:
  method-by-method protocol coverage.
- `test_bash_shell_mcp_server.py`: reference application behavior.
- `test_mcp_client.py`: asynchronous client request/event behavior, `void*`
  correlation, concurrent callbacks, notifications, and MRTR fulfillment.

Use targeted tests while developing, then run the full relevant command before
finishing.

The schema suite expects the authoritative specification checkout at
`~/develop/modelcontextprotocol`. Override it when needed:

```bash
MCP_SPEC_ROOT=/path/to/modelcontextprotocol \
  python3 -m pytest -q tests/python/test_mcp_schema_compliance.py
```

`MCP_SCHEMA_VALIDATOR_BIN` can point to a separately built validator; normally
the validator under the native Release package is used.

```mermaid
flowchart TD
    CHANGE[Code or docs change] --> BUILD[./build.sh]
    BUILD --> TARGETED[Run targeted tests]
    TARGETED --> FULL[Run relevant pytest suites]
    FULL --> LINKS[Check markdown links if docs changed]
    LINKS --> DIFF[git diff --check]
    DIFF --> DONE[Ready to summarize]
```

---

## Chapter 3 — Fixture server

`tests/cpp/server_fixture/src/` exposes a broad set of test Tools,
Resources, Prompts, Completion providers, MRTR flows, auth fixtures, registry
mutation tools, and custom methods.

Add behavior here when you need protocol-level integration coverage. Keep the
fixture explicit and deterministic so Python tests can assert exact JSON shapes.
For a detailed recipe, see
[Expanding the `libCppMcp` Test Suite](08_expanding_test_suite.md).

Common additions:

- a new test tool for a server feature;
- a temporary registry mutation path;
- a resource/provider/template for list/read tests;
- a prompt for argument validation;
- a completion provider for completion tests;
- environment-driven auth/rate-limit config.

---

## Chapter 4 — Python harness patterns

The Python harness supports stdio and HTTP clients. Prefer adding tests that run
on both transports unless behavior is transport-specific.

Useful patterns:

- `_make_discovered(...)` to create a client and call `server/discover`;
- `_enable_tasks(...)` to declare the tasks extension;
- `_tool_call(...)` for ordinary tools;
- `_start_task(...)` and `_poll_task(...)` for tasks;
- event recorder helpers for SSE notifications/progress.

When testing errors, assert the JSON-RPC error code and relevant `data` fields.
When testing HTTP routing, assert both HTTP status and JSON-RPC error shape.

---

## Chapter 5 — Debugging request failures

Classify the failure before editing code:

| Symptom | Likely layer |
| --- | --- |
| invalid JSON response | codec/transport/stdout pollution |
| HTTP 415 | `Content-Type` check in `PocoTransport` |
| HTTP 406 | `Accept` check in `PocoTransport` |
| `HeaderMismatch` | SEP-2243 header/body validation |
| missing `_meta` error | `MCPServer` protocol admission |
| schema-compliance failure | compare the instance location with `schema/2026-07-28/schema.json` before changing code or tests |
| method not found | handler registration or method constant |
| invalid params | handler-specific validation |
| no progress notification | missing progress token or no SSE stream |
| stale progress dropped | monotonic progress state |
| task owner mismatch | principal stamping or task lookup |
| list_changed over-broadcast | subscription capability filters |

Use logs on stderr, not stdout, for stdio servers.

---

## Chapter 6 — Reference bash server

The bash shell server under `examples/bash_shell/server` is the main
example application. It demonstrates:

- Tools (`shell_create`, `shell_execute`, `shell_list`, `shell_close`);
- task-capable command execution;
- dynamic resources from shell working directories;
- resource templates;
- prompts;
- completion provider;
- principal-scoped shell ownership.

If public APIs change, update the example in the same change. If protocol
behavior changes, update example tests.

---

## Chapter 7 — Documentation workflow

Docs are part of the implementation. Update them with behavior changes.

Current structure:

- server user docs: `docs/server/user/`
- server contributor docs: `docs/server/contributor/`
- client user docs: `docs/client/user/`
- client contributor docs: `docs/client/contributor/`

Use numbered filenames so readers can discover the starting point. Use
`00_start_here.md` or `00_start_here_for_contributors.md` for entry points.
The client guide also uses `00_start_here.md` and chapters `01` through `11` to
grow one console client from basics to advanced features.

After changing links, run a relative-link check or inspect links manually.

---

## Chapter 8 — Code style and invariants

Important invariants:

- PIMPL facade methods should forward to `impl_`.
- Guaranteed internal pointers should be asserted at construction/binding
  boundaries.
- Avoid duplicate guard checks across caller/callee boundaries.
- Handler registries should snapshot before invoking user code.
- Public headers should describe MCP concepts, not private implementation
  details.
- `server/discover` is discovery, not session initialization.
- No JSON-RPC batches.
- No stdout logs in stdio mode.
- No deprecated compatibility surface unless intentionally reintroduced.

When in doubt, keep validation at the authoritative component boundary.

---

## Chapter 9 — Useful searches

Targeted searches after common changes:

```bash
grep -R "initialize\|initialized\|session_id" libCppMcp tests docs README.md
```

```bash
grep -R "LoggingHandler\|capabilities.logging\|deprecated" libCppMcp tests docs README.md
```

```bash
grep -R "methodNames\|bool .*::handle" libCppMcp/src/server
```

```bash
grep -R "sendProgressNotification\|ProgressRegistry" libCppMcp/src/server
```

Use the repository's search tools rather than broad shell greps when working in
the assistant environment, but these commands document what to look for.

---

## Chapter 10 — Finish checklist

Before calling a server-library change done:

1. `./build.sh`
2. targeted tests for the changed feature;
3. full relevant pytest command;
4. `git diff --check`;
5. relative markdown link check when docs changed;
6. `./build.sh --component docs` when only Doxygen output needs regeneration;
7. update README/tutorial indexes if files moved;
8. inspect public header changes for accidental API exposure;
9. inspect examples/tests for stale terminology.
