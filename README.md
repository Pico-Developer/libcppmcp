# Native MCP C++ Framework

`libCppMcp` is a C++17 static library for building Model Context Protocol (MCP)
servers and asynchronous MCP clients on Windows, Linux, macOS, and AOSP.
Version 1.0.0 targets the local MCP **2026-07-28** stateless protocol.

The short version:

- the server framework exposes Tools, Resources, Resource Templates, Prompts,
  Completion, Tasks, MRTR, notifications, subscriptions, auth, and rate limits;
- the client framework is non-blocking and delivers responses, notifications,
  failures, and MRTR input requests through one event callback;
- discovery is `server/discover`, not an initialize/session handshake;
- every request carries protocol version and client capabilities in
  `params._meta`; client identity and log level are optional;
- stdio and Streamable HTTP transports accept one JSON-RPC object per message;
- MCP messages over Streamable HTTP use POST and validate SEP-2243 routing
  headers; GET is reserved for configured OAuth protected-resource metadata;
- long-lived work uses explicit ids: task ids, subscription ids, resource URIs,
  shell ids, progress tokens, and authenticated principals.

## Status and compatibility

| Area | Current support |
| --- | --- |
| Library version | 1.0.0; stable API under SemVer (breaking changes require a major bump) |
| MCP protocol | 2026-07-28 only |
| Older MCP revisions | Not supported; there is no `initialize` or legacy session fallback |
| Language | C++17 |
| Library form | Static library with an exported CMake target |
| Platforms | Windows x64, Linux x64/arm64, macOS x64/arm64, and AOSP through the Android NDK |
| Server transports | Built-in stdio and Streamable HTTP plus custom transports on every target |
| Client transports | Built-in child-process stdio and Streamable HTTP plus custom transports on every target |
| CI | Style, schema-backed protocol tests, Linux/macOS/Windows builds, and AOSP arm64 |

The local checkout at `~/develop/modelcontextprotocol` is the authoritative
specification source for the schema and compliance tests. Set `MCP_SPEC_ROOT`
when your checkout is elsewhere.

## Start here

| Goal | Read this |
| --- | --- |
| Find your way around the documentation | [Documentation guide](docs/usage.md) |
| Build and smoke-test the repository | [Quick start](#quick-start) |
| Build for Windows, Linux, macOS, or AOSP | [Platform build guide](docs/platforms.md) |
| Build a server with Tools, Resources, Prompts, Tasks, auth, and tests | [Server tutorial reading guide](docs/server/user/00_start_here.md) |
| Build an MCP client | [Guided MCP Client Guide](docs/client/user/00_start_here.md) |
| Use optional server helpers for schemas, arguments, and results | [Server helper guide](docs/server/user/13_server_helpers.md) |
| Add an extension-defined server method | [Custom methods and experimental capabilities](docs/server/user/14_custom_methods_and_experimental_capabilities.md) |
| Understand server cache hints and automatic pagination | [Server caching and pagination](docs/server/user/15_caching_and_pagination.md) |
| Add client caching and robust pagination | [Caching and pagination](docs/client/user/14_caching_and_pagination.md) |
| Build, link, package, or run tests | [Building, Linking, and Testing](docs/server/user/10_building_linking_testing.md) |
| Browse the public C++ API reference | Run `./build.sh --component docs`, then open `docs/doxygen/user/index.html` |
| Browse the complete contributor reference | Run `./build.sh --component docs`, then open `docs/doxygen/contributor/index.html` |
| Change MCP server internals | [Server contributor guide](docs/server/contributor/00_start_here_for_contributors.md) |
| Change MCP client internals | [Client contributor guide](docs/client/contributor/00_start_here_for_contributors.md) |
| Review licensing and contributors | [Apache 2.0 License](LICENSE), [NOTICE](NOTICE), [CLA](CLA.md), [contributors](CONTRIBUTOR), [contributing guide](CONTRIBUTING.md), and [third-party notices](THIRD_PARTY_NOTICES.md) |
| Check current compliance status | [Todo.md](Todo.md) |

## Quick start

Install the [required build dependencies](#prerequisites), then run:

```bash
./build.sh
```

By default, `build.sh` runs the strict style gate, builds Release and Debug
packages for macOS, Linux, Windows x64, and AOSP, compiles tests and examples,
validates packages, and regenerates both Doxygen trees. Missing compilers, SDKs,
or Doxygen are offered for installation before the build retries. Every target
gets an independent package prefix:

```text
out/<platform>/<architecture>/<release|debug>/
```

If the build stops at formatting or clang-tidy diagnostics, run:

```bash
./scripts/format.sh
./build.sh
```

`scripts/format.sh` applies clang-format and the clang-tidy fixes that LLVM can safely
generate, then reruns the strict style gate. Diagnostics without an automatic
fix still require a manual code change.

Build only one component when you do not need everything:

```bash
./build.sh --component library
./build.sh --component examples --release-only host
./build.sh --component docs
```

`library` builds and validates only the CppMcp package. `examples` builds the
examples plus the library they link against, without fixtures/tests or Doxygen.
`docs` regenerates only `docs/doxygen/user` and
`docs/doxygen/contributor`; platform and configuration selectors do not apply.
The style gate follows the same component scope: `library` checks library C++,
`examples` checks library plus example C++, and the default `all` checks every
first-party C++ source.

Select platforms or configurations for `all`, `library`, or `examples`:

```bash
./build.sh macos
./build.sh linux windows
./build.sh --release-only aosp
```

For the examples below, set the native Release prefix once:

```bash
case "$(uname -s)" in
  Darwin) NATIVE_OUT="out/macos/$(uname -m | sed 's/x86_64/x64/')/release" ;;
  Linux)  NATIVE_OUT="out/linux/$(uname -m | sed -e 's/x86_64/x64/' -e 's/aarch64/arm64/')/release" ;;
esac
```

The quickest functional smoke test launches the packaged reference server as a
child process, discovers it, lists its Tools, and exits:

```bash
"${NATIVE_OUT}/bin/console_client" \
  --stdio "${NATIVE_OUT}/bin/mcp_bash_server" --stdio
```

The 3D math pair starts with simple scalar addition/multiplication, then
exercises inline 3D math, Task-backed matrix multiplication, and a bundled JPEG
Resource:

```bash
"${NATIVE_OUT}/bin/math3d_client" \
  --stdio "${NATIVE_OUT}/bin/math3d_server" --stdio
```

Run the complete non-Inspector pytest suite after the build:

```bash
./test.sh --mode automated
```

## Repository layout

| Path | Purpose |
| --- | --- |
| `libCppMcp/include/` | Public client, server, and common headers packaged for embedders. |
| `libCppMcp/include/client/helper/` | Optional stateless ClientEvent extraction helpers. |
| `libCppMcp/include/common/helper/` | Optional JSON-neutral helpers shared by client and server applications. |
| `libCppMcp/include/server/helper/` | Optional schema, MRTR, and result helpers specific to server applications. |
| `libCppMcp/private/` | Internal implementation headers used while building the library; not copied to installed package prefixes. |
| `libCppMcp/src/` | Library implementation. |
| `examples/bash_shell/server/` | Reference server exposing an interactive bash workflow as MCP Tools, Resources, Resource Templates, Prompts, Tasks, and auth examples. |
| `tests/cpp/server_fixture/` | C++ fixture server used by pytest integration/spec tests. |
| `tests/cpp/client_fixture/` | C++ fixture client used by pytest integration tests. |
| `tests/cpp/schema_validator/` | Persistent Draft 2020-12 schema-validation fixture. |
| `tests/cpp/package_consumer/` | Clean downstream installed-package consumer. |
| `tests/python/` | Pytest protocol, example, build, security, and Inspector suites. |
| `docs/usage.md` | Documentation guide: which folder to read and who it is for. |
| `docs/server/user/` | Server-user tutorials. |
| `docs/client/user/` | Client-user tutorials. |
| `docs/server/contributor/` | Internal architecture and contributor documentation. |
| `docs/client/contributor/` | MCPClient architecture and contributor documentation. |
| `docs/doxygen/user/` | Generated reference for public headers only. |
| `docs/doxygen/contributor/` | Generated reference for all first-party C++ sources. |
| `docs/platforms.md` | Exact build profiles and commands for every target platform. |
| `examples/` | Sample projects grouped as `examples/<project>/{server,client}` (hello, hello_universe, bash_shell, notes, math3d, console). |
| `scripts/` | Package verification, tool discovery, and Inspector helpers. |
| `scripts/format.sh` | Applies available clang-format/clang-tidy fixes, then verifies style. |
| `clean.sh` | Removes generated build artifacts and temporary files (`--dry-run`, `--doxygen`). |
| `third_party/` | License texts for third-party content copied into packages. |
| `LICENSE` | Canonical Apache 2.0 license for the project. |
| `NOTICE` | Apache 2.0 attribution notice. |
| `CONTRIBUTOR` | Contributor record; Praveen Babu J D is the main contributor. |
| `CHANGELOG.md` | Notable changes per version. |
| `SECURITY.md` | Supported versions and private vulnerability reporting. |
| `THIRD_PARTY_NOTICES.md` | Dependency attribution and redistribution notes. |

## Implemented protocol surface

`libCppMcp` implements these MCP 2026-07-28 surfaces on top of JSON-RPC 2.0:

- **Discovery and versioning**: `server/discover`, supported protocol versions,
  capability discovery, and per-request protocol-version validation.
- **Tools**: `tools/list`, `tools/call`, tool annotations, input/output schema
  validation, task-capable tool results, progress, and cancellation.
- **Resources**: `resources/list`, `resources/read`, dynamic Resource Providers,
  RFC 6570 Resource Templates, resource subscriptions, and resource-update
  notifications.
- **Prompts and completion**: `prompts/list`, `prompts/get`, and
  `completion/complete` for prompt and resource-template arguments.
- **Notifications and subscriptions**: request-scoped progress and log
  (`notifications/message`) notifications, list-changed notifications, resource
  updates, task updates, and `subscriptions/listen` streams that carry an
  `io.modelcontextprotocol/subscriptionId` on every frame. Listen filters live
  under required `params.notifications`; the first frame echoes the subset the
  server accepted. The client timeout passed to `listen()` covers establishment
  and acknowledgement, not idle time after `SubscriptionStarted`.
- **MRTR input flows**: `input_required` results for sampling
  (`sampling/createMessage`), elicitation (`elicitation/create`), and roots
  (`roots/list`), resumed through `inputResponses` and optional `requestState`.
  Raw `requestState` is application-controlled and must not be trusted. The
  library provides HMAC-SHA-256 and AES-256-GCM helpers that bind protected state
  to protocol, method, principal, expiry, and request digest. These bindings
  limit replay context and time but do not make a token single-use. The client
  drives these round-trips without blocking and emits `CustomRequest` for
  structurally valid extension-defined MRTR methods.
- **Caching (SEP-2549)**: `ttlMs` + `cacheScope` hints on cacheable complete
  results (`server/discover`, `*/list`, `resources/read`).
- **Tasks extension** (`io.modelcontextprotocol/tasks`): `tasks/get`,
  `tasks/update`, `tasks/cancel`, `CreateTaskResult`, `DetailedTask`, TTL and
  poll hints, owner/principal isolation, partial input-response accumulation,
  and task-owned continuation state that is never exposed as `requestState`.
- **Auth and rate limiting**: the server acts as an OAuth 2.0/2.1 **resource
  server** — it validates bearer tokens and enforces scopes but does not issue
  them (no authorization-server endpoints, PKCE, or dynamic client
  registration). Includes RFC 9728 OAuth protected-resource metadata, JWT/JWKS
  validation (mandatory audience binding, algorithm allowlist, key-type
  pinning, issuer-host-pinned JWKS URLs, duplicate-key rejection, bounded stale
  key grace), custom authentication/authorization callbacks, method/object
  scope checks, an authoritative verified-scope snapshot that custom callbacks
  cannot escalate, trusted principal + scope stamping, and server-owned rate
  limiter rules.
- **Streamable HTTP routing headers**: `MCP-Protocol-Version`, `Mcp-Method`,
  `Mcp-Name`, and `Mcp-Param-*` validation for JSON-body/header consistency.
  Non-ASCII header values use the SEP-2243 `=?base64?...?=` sentinel with
  standard base64.

See the server tutorials for application-facing usage and the contributor docs for
the internal request flow.

## Public API at a glance

Server applications normally use:

- `CppMcpServer::ServerCreateInfo` and `CppMcpServer::MCPServer`;
- `Tool`, `Resource`, `ResourceProvider`, `ResourceTemplate`, `Prompt`, and
  `CompletionProvider` subclasses registered through `registerObject`;
- `MethodHandler` for extension-defined JSON-RPC methods;
- `RequestContext`, `InputContext`, `RateLimiter`, OAuth/auth callbacks, and
  request-state protection helpers for advanced behavior.
- optional headers under `server/helper/` for common Tool schemas, MRTR retry
  responses, and common result construction;
- `CppMcp::JsonHelper` under `common/helper/` for simple serialized-object
  field extraction.

Client applications normally use:

- `CppMcpClient::ClientCreateInfo` and `CppMcpClient::MCPClient`;
- one immutable `EventCallback` receiving `ClientEvent` values;
- non-blocking request helpers such as `discover`, `listTools`, `callTool`,
  `readResource`, `getPrompt`, `listen`, and the Task helpers;
- a `ClientEvent::data_jsonval` string containing the complete JSON event data;
- optional headers under `client/helper/` that return owned typed values for
  standard events;
- `CppMcp::JsonHelper` under `common/helper/` for a few known fields inside
  application-defined object JSON;
- typed canonical and extension-defined MRTR values under `common/MRTR.h`,
  extracted through `InputRequestEventHelper` and fulfilled through the single
  typed `provideInput` method.

Shared JSON-library-neutral protocol models live under `common/MCPTypes.h` and
`common/MRTR.h`. They cover request identifiers, progress tokens,
client/server capabilities, icons, implementation metadata, standard content
blocks, completed Tool/Prompt/Resource results, canonical/custom MRTR, and Task
state. Both headers avoid a public JSON-library dependency. Open JSON is carried
directly in `std::string`. Identifiers ending in `_jsonObj` require one complete
JSON object; identifiers ending in `_jsonval` accept any complete JSON value.

Construction-time identity, capabilities, icons, `_meta`, and Tool schemas use
neutral models. Tool, Prompt, and Resource implementations receive neutral
arguments/context and return typed result variants. Completion providers use
string-map context, while Resource Templates are metadata-only as defined by
MCP. Custom method handlers receive typed `RequestContext` plus serialized
params and return serialized results or typed JSON-RPC errors.
Progress/log/notification APIs and the normal server RPC object family are
neutral too. Normal client calls accept typed values or serialized object
strings; client events carry `data_jsonval`; standard event helpers return owned
typed results;
and malformed built-in results become deterministic `RequestFailed` events.
Canonical sampling, elicitation, and roots MRTR requests/responses use neutral
typed variants; custom MRTR uses explicit JSON-object strings. Authentication
callbacks receive typed identifiers plus named JSON strings for payload,
metadata, claims, and authorization data, while verified OAuth scopes remain a
separate trusted snapshot. Task `inputRequests` and `tasks/update` reuse the
same typed MRTR variants.

Custom client/server transports also exchange serialized JSON-RPC bytes,
typed request ids, and typed Tool definitions without exposing a JSON DOM
library. Every installed header is now JSON-library-neutral. `jsoncons`
remains a private implementation/build dependency only; downstream consumers
do not include, find, or link it.

The compiled examples demonstrate both application choices:

- `examples/console/client` uses typed helpers and fixed JSON strings
  without including or linking a JSON library;
- `examples/math3d/client` uses POCO JSON for dynamic matrices and serializes
  once into `std::string`.

The shared `CppMcp::JsonHelper` under `common/helper/` extracts primitive
members, nested object strings, arbitrary member JSON, and string arrays from
serialized JSON objects for either client or server applications.

Optional server helpers under `server/helper/` cover common object Tool schemas,
typed MRTR response lookup, one-message Prompt results, one-content Resource
results, and prefix Completion filtering.
They preserve missing-versus-empty array semantics, validate Resource
URI/Base64 inputs early, and enforce the MCP 100-value Completion limit. They
are additive conveniences; advanced JSON and schemas remain application-owned.

Both sides can select `CppMcp::TransportKind::Stdio`,
`CppMcp::TransportKind::StreamableHttp`, or
`CppMcp::TransportKind::Custom`. The complete generated declaration reference
is under `docs/doxygen/user/`.

Sampling and roots remain supported because they are members of the canonical
2026-07-28 MRTR union, but both are deprecated by SEP-2577 for eventual
removal. Elicitation is not deprecated.

## Release readiness

The repository has strict clang-format/clang-tidy gates, Release and Debug
builds, schema-backed protocol tests, focused C++ self-tests, compiled tutorial
examples, generated Doxygen references, and a clean downstream CMake package
consumer check. First-party code builds warning-clean under
`-Wall -Wextra -Wpedantic -Wshadow`; CI promotes those warnings to errors
(`CPPMCP_WERROR=ON`) and runs an AddressSanitizer + UndefinedBehaviorSanitizer
job over the self-tests and stdio integration. Sanitizers are not part of the
default local `build.sh` pipeline.

The project is released under the [Apache License 2.0](LICENSE). The repository now
contains local/CI build definitions for Windows, Linux, macOS, and AOSP; see the
[Platform Build Guide](docs/platforms.md).

## Prerequisites

- C++17 compiler (`AppleClang`, Clang, or GCC)
- CMake 3.15+
- Ninja
- Zig for cross-compiling desktop targets
- Android command-line tools and NDK for AOSP packages
- POCO `Net`, `NetSSL`, `Crypto`, `Util`, and `Foundation`; the optional
  Math3D client example also uses POCO `JSON`
- OpenSSL Crypto and SSL; OpenSSL 3 is supported
- Perl and GNU Make when building pinned cross-target dependencies
- Python 3.10+ and `pytest` for tests and verified tool installers
- LLVM `clang-format`, `clang-tidy`, and `run-clang-tidy` for the mandatory
  style gate
- Node.js 22.19 or newer when running MCP Inspector; npm is needed only if you
  approve an Inspector download
- Doxygen only when generating the HTML API reference

Internally, `jsoncons` is used for JSON parsing and JSON Schema 2020-12
validation. When no build target supplies it, CMake fetches the pinned
`v1.8.1` source archive and verifies its SHA-256 before extraction. It is not
installed or exported as part of CppMcp.

macOS:

```bash
brew install cmake ninja poco openssl@3 llvm zig perl make doxygen
brew install --cask android-commandlinetools
python3 -m pip install pytest
```

Ubuntu/Debian:

```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake make ninja-build perl libpoco-dev libssl-dev \
  clang-format clang-tidy clang-tools doxygen python3-pytest
```

`build.sh`, `check_style.sh`, and `generate_doxygen.sh` can offer to install
missing build, LLVM, or Doxygen tooling. Pass `--install-missing` for explicit
non-interactive approval, or `--no-install-missing` to fail without prompting.
On Windows, run `build.sh` from Git Bash; native Visual Studio/vcpkg commands
are documented in the
[Platform Build Guide](docs/platforms.md).

POCO and OpenSSL are mandatory on every platform. Native builds use
package-manager installations. Cross builds create pinned, checksum-verified
static target packages and merge them into the corresponding `out/` prefix.
The canonical tool/dependency versions and archive digests live in
`cmake/CppMcpDependencies.cmake`. See the
[Platform Build Guide](docs/platforms.md).
Automatic cross-tool discovery uses those pinned Zig/NDK versions unless an
explicit override is supplied.

## Build and package

Build and package from the repository root:

```bash
./build.sh
```

Packaged artifacts are written to `out/`:

- `out/macos/<arch>/<config>/`
- `out/linux/<arch>/<config>/`
- `out/windows/x64/<config>/`
- `out/aosp/<abi>/<config>/`

Each package prefix contains:

- `bin/` — portable fixtures and examples, including `math3d_server`,
  `math3d_client`, and `mcpfolder/praveen.jpeg`; desktop POSIX packages also
  include `mcp_bash_server`;
- `lib/libCppMcp.a` — the target static library;
- `include/CppMcp/` — installed public headers;
- `lib/cmake/CppMcp/CppMcpConfig.cmake` — relocatable package configuration;
- `share/licenses/` and `share/doc/` — license, contributor, and notice files.

Only project headers under `libCppMcp/include/` are installed into
each `<package>/include/CppMcp/`; internal headers under `libCppMcp/private/`
are never packaged. Pinned `jsoncons` headers and CMake metadata are also not
installed.

The default `all` component generates the HTML API reference. Regenerate only
the documentation with:

```bash
./build.sh --component docs
```

This delegates to `generate_doxygen.sh`, which deletes both previous output
trees before generation so stale files cannot survive. It validates public
Doxygen comments with warnings treated as errors and writes:

- `docs/doxygen/user/index.html`: public headers from `libCppMcp/include/`;
- `docs/doxygen/contributor/index.html`: all first-party C++ library,
  implementation, example, and test sources.

If Doxygen is missing, an interactive run offers to install it and retry. Use
`./build.sh --install-missing --component docs` for an unattended run, or
`--no-install-missing` to require an existing installation.

Use the installed CMake target from another project:

```cmake
find_package(CppMcp 1.0 CONFIG REQUIRED)
target_link_libraries(my_mcp_app PRIVATE CppMcp::CppMcp)
```

Configure the downstream project with `-DCMAKE_PREFIX_PATH=/path/to/mymcp/out`.
The exported target carries the required POCO, OpenSSL, include, and C++17
requirements. It has no downstream jsoncons dependency.

Cross-built packages contain target POCO/OpenSSL
headers, static libraries, CMake metadata, and license texts. Native packages
continue to reference compatible system POCO/OpenSSL installations. See
[Third-Party Notices](THIRD_PARTY_NOTICES.md).

For CMake linking examples, packaged static-library usage, and troubleshooting,
read [Building, Linking, and Testing](docs/server/user/10_building_linking_testing.md).

## Minimal server

```cpp
#include "server/MCPServer.h"

#include <utility>

int main() {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "example-server";
  info.implementation.version = "1.0.0";
  info.instructions = "Use tools for actions and resources for context.";

  CppMcpServer::MCPServer server(std::move(info));
  server.start();  // stdio; blocks on newline-delimited JSON-RPC objects
  return 0;
}
```

Streamable HTTP:

```cpp
CppMcpServer::ServerCreateInfo info;
info.implementation.name = "example-server";
info.implementation.version = "1.0.0";
info.transportKind = CppMcp::TransportKind::StreamableHttp;
info.port = 8080;

CppMcpServer::MCPServer server(std::move(info));
server.start();
```

`start()` blocks. An owner/control thread can call `server.stop()` to terminate
the run and wait for admitted requests and tasks to drain. Server instances are
single-run and cannot be restarted after `stop()`.

Register capabilities through the single `registerObject` entry point — the
server routes each object to the correct registry by its runtime type:

```cpp
server.registerObject(my_tool);
server.registerObject(my_resource);
server.registerObject(my_provider);
server.registerObject(my_template);
server.registerObject(my_prompt);
server.registerObject(my_completion_provider);
```

To remove an object at runtime, keep its `shared_ptr` and pass it to
`unregisterObject(my_tool)`.

Learn the full server workflow starting with the
[MCP Concepts Primer](docs/server/user/01_mcp_concepts_primer.md) and
[Getting Started](docs/server/user/02_getting_started_server.md),
then continue with the feature tutorials listed below.

## Minimal client

```cpp
#include "client/MCPClient.h"

#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <utility>

struct AppState {
  std::mutex mutex;
  std::condition_variable condition;
  bool finished = false;
};

void handleClientEvent(AppState *state, CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
  using EventType = CppMcpClient::ClientEventType;

  if (event.type != EventType::Discovery &&
      event.type != EventType::RequestFailed &&
      event.type != EventType::RequestTimedOut &&
      event.type != EventType::TransportError) {
    return;
  }

  std::cout << event.data_jsonval << '\n';
  std::lock_guard<std::mutex> lock(state->mutex);
  state->finished = true;
  state->condition.notify_all();
  (void)client;
}

int main() {
  AppState state;

  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "example-client";
  info.implementation.version = "1.0.0";
  info.transportKind = CppMcp::TransportKind::Stdio;
  info.command = {"/path/to/mcp_bash_server", "--stdio"};
  info.eventCallback =
      std::bind(handleClientEvent, &state, std::placeholders::_1,
                std::placeholders::_2);

  CppMcpClient::MCPClient client(std::move(info));
  client.start();
  if (client.discover() == 0) {
    std::cerr << "Discovery could not be submitted.\n";
    client.stop();
    return 1;
  }

  {
    std::unique_lock<std::mutex> lock(state.mutex);
    while (!state.finished) {
      state.condition.wait(lock);
    }
  }

  client.stop();
  return 0;
}
```

Client calls are asynchronous: a nonzero `RequestHandle` means the request was
accepted for processing, not that it completed. Results arrive through
`eventCallback`, which may run concurrently on multiple client-owned threads.
Application callback state must therefore be thread-safe.

`ClientCreateInfo` uses typed, JSON-library-neutral identity and capability
models:

```cpp
info.implementation.name = "example-client";
info.implementation.version = "1.0.0";
info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
    std::string("{}");
```

Known capabilities are represented by typed optional members. Experimental and
extension settings are `std::string` values named with `_jsonObj`, so each must
contain one complete serialized JSON object produced by any JSON library.
Construction rejects malformed serialized values and unprefixed extension
identifiers.

For Streamable HTTP, set `transportKind = CppMcp::TransportKind::StreamableHttp`
and `serverUrl` instead of `command`. The HTTP transport mirrors stateless
request metadata into SEP-2243 HTTP routing headers and can consume JSON or
request-scoped SSE responses. `stop()` cancels pending logical requests,
terminates in-flight transport work, and drains old callbacks. A later
`start()` creates a fresh run from the immutable `ClientCreateInfo`. Calls
before `start()` or while stopped return handle `0`. Do not call blocking
`start()` or `stop()` from a client-owned request, subscription, or event worker;
schedule lifecycle work on an application control thread.

For `listen()`, the logical timeout applies until the subscription
acknowledgement arrives. Once `SubscriptionStarted` is delivered, an idle
stream remains active until cancellation, graceful completion, transport
failure, or `stop()`; keepalive traffic is not required.

Read the complete, beginner-first client guide in
[Start Here: The `libCppMcp` Client Guide](docs/client/user/00_start_here.md).

## Canonical specification checks

The compliance suite validates real request/response traffic and the canonical
examples against `schema/2026-07-28/schema.json` from the local
`modelcontextprotocol` checkout. That MCP schema declares JSON Schema Draft
2020-12:

```bash
MCP_SPEC_ROOT=~/develop/modelcontextprotocol \
  python3 -m pytest -q tests/python/test_mcp_schema_compliance.py
```

`./build.sh` packages the test-only validator under the native Release
prefix—for example, `out/macos/arm64/release/bin/mcp_schema_validator`. Set
`MCP_SCHEMA_VALIDATOR_BIN` only when using a validator built at another path.
The suite intentionally fails if the
2026-07-28 schema or validator is missing, so compliance cannot silently be
skipped.

## Run the reference server

After `./build.sh`:

```bash
"${NATIVE_OUT}/bin/mcp_bash_server" --stdio
```

```bash
"${NATIVE_OUT}/bin/mcp_bash_server" --http --port 8080
```

The bash reference server demonstrates:

- shell lifecycle Tools: `shell_create`, `shell_execute`, `shell_list`,
  `shell_close`;
- principal/owner-scoped shell ids;
- synchronous and task-capable command execution;
- file Resources derived from active shells;
- a `shell://{shellId}{path}` Resource Template;
- reusable Prompts such as `shell_usage_guide`, `analyze_output`, and
  `system_info_script`;
- argument Completion for the `analyze_output` Prompt;
- resource list-change notifications and request-scoped progress while reading
  files.

The broader `mcp_test_server` fixture and pytest suite cover OAuth/custom auth,
authorization, rate limiting, cancellation, subscriptions, MRTR, malformed
traffic, security limits, all canonical core request/result-response surfaces,
all core server notification variants, and the Tasks extension lifecycle.

## Tests and Inspector

Run the complete non-Inspector pytest suite against the packaged artifacts:

```bash
./test.sh --mode automated
```

Native C++ smoke and stdio checks are also registered with CTest:

```bash
ctest --test-dir build/targets/<platform>-<arch>-<configuration> \
  --output-on-failure
```

`./test.sh` without arguments opens an interactive choice menu. Inspector
tests are separate because they require Node.js 22.19 or newer and can require
a browser or human confirmation.

The runner requires the tested `@modelcontextprotocol/inspector@2.0.0`
release. It checks `MCP_INSPECTOR_BIN`, `PATH`, the repository's
`node_modules`, its user cache, and npm's existing `_npx` cache, but ignores
older Inspector installations. Older releases use the removed `initialize`
handshake and cannot connect to this MCP 2026-07-28-only server.

When Inspector 2.0.0 is unavailable, an interactive terminal asks before
installing it under
`${XDG_CACHE_HOME:-~/.cache}/libCppMcp/inspector`. The runner never downloads
Inspector silently. Approve without a prompt by passing `--yes` or
`--auto-accept`:

Inspector examples:

```bash
./test.sh --mode inspector --inspector-transport stdio --inspector-run automated
./test.sh --mode inspector --inspector-transport http --inspector-run interactive
./test.sh --mode inspector --inspector-transport all --inspector-run automated --yes
```

To inspect your own server instead of the repository fixture, run:

```bash
./scripts/start_inspector.sh
```

The launcher asks whether to use stdio or Streamable HTTP:

- for **stdio**, provide the executable, each command argument separately, and
  optional working-directory/environment settings. Inspector starts a fresh
  server process because it cannot attach to an already-running stdio process;
- for **HTTP**, start the server first, then provide its MCP endpoint URL and
  any optional headers such as `Authorization: Bearer <token>`.

The generated connection uses `protocolEra: "modern"`. Its temporary
configuration is readable only by the current user and is deleted when
Inspector exits. Each launch selects free Web UI and sandbox ports, avoiding
collisions with any Inspector instance already using the default `6274`/`6277`
ports. Use `--yes` to approve installing the pinned Inspector when missing, or
`--no-open-browser` to print the Web UI URL without opening it.

Set `MCP_INSPECTOR_BIN` to use a specific Inspector 2.0.0 executable. The
resolver rejects any other package version:

```bash
INSPECTOR_BIN="$(python3 scripts/inspector_tools.py ensure)"
printf '%s\n' "${INSPECTOR_BIN}"
```

The `ensure` command prompts if installation is necessary. Add `--yes` for
explicit non-interactive consent, or `--no-prompt` to require an already
installed or cached executable.

Both automated and interactive runners create a temporary read-only Inspector
configuration with `protocolEra: "modern"`. This makes Inspector send
`server/discover` and the required per-request `_meta` instead of an
`initialize` handshake, which this protocol revision does not use. Inspector
protocol failures fail the test; they
are not converted into skips. Pure Inspector runner helper tests remain in the
default suite because they do not require the external Inspector package.

For fixture design and coverage conventions, read
[Expanding the server test suite](docs/server/contributor/08_expanding_test_suite.md).

### Quality gates

Before release or contribution, run:

```bash
./check_style.sh
./build.sh
MCP_SPEC_ROOT=~/develop/modelcontextprotocol \
  python3 -m pytest -q tests/python
./build.sh --component docs
git diff --check
```

- `check_style.sh` checks all first-party C++ with Google-style clang-format and
  parallel clang-tidy, including naming and declaration-only-header rules.
- `scripts/format.sh` applies available automatic formatting and convention fixes,
  then invokes `check_style.sh`; remaining diagnostics require manual changes.
- `build.sh` defaults to the complete platform build, examples/tests, package
  validation, and Doxygen; `--component` narrows that scope.
- pytest exercises stdio and HTTP behavior plus the canonical MCP schema.
  Inspector-marked tests are deselected by default.
- the docs component uses `generate_doxygen.sh`, which replaces both generated
  documentation trees and fails on incomplete public Doxygen.

## Documentation index

### Server-user tutorials

1. [Start Here: the guided server guide](docs/server/user/00_start_here.md)
2. [MCP Concepts Primer](docs/server/user/01_mcp_concepts_primer.md)
3. [Getting Started](docs/server/user/02_getting_started_server.md)
4. [Tools and Tasks](docs/server/user/03_tools_and_tasks.md)
5. [Resources, Providers, and Templates](docs/server/user/04_resources_providers_templates.md)
6. [Prompts and Completion](docs/server/user/05_prompts_and_completion.md)
7. [Notifications, Subscriptions, and Progress](docs/server/user/06_notifications_subscriptions_progress.md)
8. [Multi Round-Trip Requests (MRTR)](docs/server/user/07_mrtr.md)
9. [Authentication and Authorization](docs/server/user/08_authentication_authorization.md)
10. [Rate Limiting](docs/server/user/09_rate_limiting.md)
11. [Building, Linking, and Testing](docs/server/user/10_building_linking_testing.md)
12. [The Complete Notes Server](docs/server/user/11_complete_notes_server.md)
13. [A 3D Math Server](docs/server/user/12_3d_math_server.md)
14. [Optional Server Helpers](docs/server/user/13_server_helpers.md)
15. [Custom Methods and Experimental Capabilities](docs/server/user/14_custom_methods_and_experimental_capabilities.md)
16. [Caching and Pagination](docs/server/user/15_caching_and_pagination.md)

### Client-user tutorials

1. [Start Here: the guided client guide](docs/client/user/00_start_here.md)
2. [MCP Client Concepts](docs/client/user/01_mcp_client_concepts.md)
3. [Your First Client](docs/client/user/02_first_client.md)
4. [Events and Correlation](docs/client/user/03_events_and_correlation.md)
5. [Optional Event Data Helpers](docs/client/user/04_event_data_helpers.md)
6. [Calling Server Features](docs/client/user/05_calling_server_features.md)
7. [Notifications and Subscriptions](docs/client/user/06_notifications_and_subscriptions.md)
8. [Multi Round-Trip Requests](docs/client/user/07_mrtr_and_custom_requests.md)
9. [Tasks](docs/client/user/08_tasks.md)
10. [Lifecycle and Transports](docs/client/user/09_lifecycle_and_transports.md)
11. [Errors, Timeouts, and Threading](docs/client/user/10_errors_timeouts_threading.md)
12. [Building and Testing](docs/client/user/11_building_testing.md)
13. [The Complete Console Client](docs/client/user/12_complete_console_client.md)
14. [A Client for the 3D Math Server](docs/client/user/13_3d_math_client.md)
15. [Caching and Pagination](docs/client/user/14_caching_and_pagination.md)

### Platform guide

1. [Platform build guide](docs/platforms.md)

### Contributor Internals

#### Server internals

1. [Contributor start guide](docs/server/contributor/00_start_here_for_contributors.md)
2. [Server architecture](docs/server/contributor/01_server_architecture.md)
3. [Transport internals](docs/server/contributor/02_transport_internals.md)
4. [Wire protocol and dispatch internals](docs/server/contributor/03_wire_protocol_and_dispatch.md)
5. [MCP object and registry internals](docs/server/contributor/04_mcp_objects_and_registries.md)
6. [Runtime feature internals](docs/server/contributor/05_runtime_features.md)
7. [Security, auth, and rate-limit internals](docs/server/contributor/06_security_auth_rate_limit.md)
8. [Build, testing, and debugging workflow](docs/server/contributor/07_build_testing_debugging.md)
9. [Expanding the server test suite](docs/server/contributor/08_expanding_test_suite.md)
10. [Server helper architecture](docs/server/contributor/09_server_helper_architecture.md)

#### Client internals

1. [Client contributor start guide](docs/client/contributor/00_start_here_for_contributors.md)
2. [Client architecture](docs/client/contributor/01_client_architecture.md)
3. [Lifecycle and concurrency](docs/client/contributor/02_lifecycle_and_concurrency.md)
4. [Client transport internals](docs/client/contributor/03_transport_internals.md)
5. [Request and event routing](docs/client/contributor/04_request_event_routing.md)
6. [Runtime protocol features](docs/client/contributor/05_runtime_protocol_features.md)
7. [Event helper architecture](docs/client/contributor/06_event_helper_architecture.md)
8. [Extension and API boundaries](docs/client/contributor/07_extension_and_api_boundaries.md)
9. [Build and debugging workflow](docs/client/contributor/08_build_debugging_workflow.md)
10. [Expanding the client test suite](docs/client/contributor/09_expanding_client_tests.md)

## Contributing

Start with the relevant contributor guide above before modifying internals.
Keep changes focused, update tests and guided documentation together, and run
the complete [quality gates](#quality-gates). Public headers must remain
declaration-only, fully documented, and consistent with the strict PIMPL
facades used by this project.

The repository includes a GitHub Actions platform-build workflow with strict
style checks, the authoritative MCP 2026-07-28 schema suite on Linux,
Linux/macOS/Windows native builds, desktop stdio integration, full Linux arm64
and AOSP arm64-v8a cross packages, and package-consumer checks. Contributors
are still responsible for reporting local commands
and environment-dependent checks, especially for platform-specific process/IPC
changes. The main contributor is listed in [CONTRIBUTOR](CONTRIBUTOR).

## Security notes

- The bash example executes raw shell commands. Do not expose it to untrusted
  clients or networks.
- Without authentication, local/example deployments share an anonymous owner and
  command effects are those of the host user running the server.
- Streamable HTTP validates Origin for local deployment hardening and supports
  OAuth/JWT/custom auth hooks, but production deployments still need an explicit
  authorization policy.
- With built-in OAuth enabled, authorization uses the JWT-verified internal
  scope snapshot; custom authentication callback claims cannot add missing
  OAuth permissions.
- Tool implementations should validate arguments, enforce object-level access
  control, and sanitize outputs before returning content to the model.
- Treat raw MRTR `requestState` as client-carried untrusted data. Use the
  protection helpers or server-side state, and add server-side consumption
  tracking when an operation must be single-use.
- Keep secrets out of logs, `_meta`, Tool results, generated documentation, and
  committed fixture data.

This repository provides a private vulnerability-reporting channel; see
[SECURITY.md](SECURITY.md). Do not post real credentials or exploit payloads in
public examples or logs.

## License and third-party software

`libCppMcp` is released under the [Apache License 2.0](LICENSE). See the
[NOTICE](NOTICE) file for required attribution.

The main contributor is listed in [CONTRIBUTOR](CONTRIBUTOR).

`jsoncons`, POCO, OpenSSL, and POCO's bundled support code remain under their
respective licenses. Every package includes the copied `jsoncons` license and
[third-party notices](THIRD_PARTY_NOTICES.md). Cross packages also install the
exact POCO/OpenSSL and bundled-support notices used by their pinned static
dependency build.
