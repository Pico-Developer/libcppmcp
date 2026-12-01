# Using the `libCppMcp` Documentation

This page explains how the documentation is organized, who each part is for, and
where to start. Read it first if you are not sure which document you need.

## Pick your path

```mermaid
flowchart TD
    Start["What are you doing?"]
    Start -->|Build an MCP server| SU["docs/server/user/"]
    Start -->|Build an MCP client| CU["docs/client/user/"]
    Start -->|Change the library's server internals| SC["docs/server/contributor/"]
    Start -->|Change the library's client internals| CC["docs/client/contributor/"]
    Start -->|Build/package for a platform| P["docs/platforms.md"]
    Start -->|Look up an exact API signature| DX["docs/doxygen/"]
```

There are two audiences, and every folder is written for exactly one of them:

- **Users** build applications *with* the library. They include a released
  `libCppMcp` package and write their own servers or clients. They do not need
  to know how the library is implemented internally.
- **Contributors** change the library *itself* — its transports, handlers,
  wire protocol, and internal types. These guides assume you are editing
  `libCppMcp/` source.

## The documentation folders

| Folder | Target user | What it contains | Start at |
| --- | --- | --- | --- |
| [`docs/server/user/`](server/user/00_start_here.md) | Application developers building an **MCP server** | A guided, beginner-first tutorial series that builds from a minimal server up to Tools, Resources, Prompts, Tasks, auth, rate limiting, and packaging. | [`00_start_here.md`](server/user/00_start_here.md) |
| [`docs/client/user/`](client/user/00_start_here.md) | Application developers building an **MCP client** | A guided series covering the event-callback model, calling server features, notifications, MRTR, Tasks, lifecycle, and error handling. | [`00_start_here.md`](client/user/00_start_here.md) |
| [`docs/server/contributor/`](server/contributor/00_start_here_for_contributors.md) | People modifying the **server side of the library** | Internal architecture: transport internals, wire protocol and dispatch, MCP object registries, runtime features, security/auth/rate-limit internals, and how to expand the test suite. | [`00_start_here_for_contributors.md`](server/contributor/00_start_here_for_contributors.md) |
| [`docs/client/contributor/`](client/contributor/00_start_here_for_contributors.md) | People modifying the **client side of the library** | Internal architecture: client lifecycle and concurrency, transport internals, request/event routing, runtime protocol features, and event-helper design. | [`00_start_here_for_contributors.md`](client/contributor/00_start_here_for_contributors.md) |
| [`docs/platforms.md`](platforms.md) | Anyone building or packaging the library | Exact build profiles and commands for Windows, Linux, macOS, and AOSP, including cross-compilation and pinned dependencies. | [`platforms.md`](platforms.md) |
| `docs/doxygen/user/` | Application developers | Generated API reference for the **public** headers only. Open `index.html` in a browser. | Run `./build.sh --component docs` |
| `docs/doxygen/contributor/` | Contributors | Generated API reference for **all** first-party source (public + internal). Open `index.html` in a browser. | Run `./build.sh --component docs` |

The `docs/doxygen/` trees are generated, not hand-written. Regenerate them with
`./build.sh --component docs` (or `./generate_doxygen.sh`); do not edit the HTML
by hand.

## Where to start by goal

| Goal | Read this |
| --- | --- |
| Understand MCP before writing any code | [Server MCP Concepts Primer](server/user/01_mcp_concepts_primer.md) or [Client MCP Concepts](client/user/01_mcp_client_concepts.md) |
| Stand up the smallest working server | [Getting Started](server/user/02_getting_started_server.md) |
| Write your first client | [Your First Client](client/user/02_first_client.md) |
| Build, link, package, or run tests | [Building, Linking, and Testing](server/user/10_building_linking_testing.md) |
| Build for a specific platform | [Platform Build Guide](platforms.md) |
| Browse exact public API signatures | Run `./build.sh --component docs`, then open `docs/doxygen/user/index.html` |
| Change how the library works inside | The matching contributor guide above |

## Related top-level files

These live at the repository root, not under `docs/`:

- [`README.md`](../README.md) — project overview, quick start, and the full
  documentation index.
- [`CONTRIBUTING.md`](../CONTRIBUTING.md) and [`CLA.md`](../CLA.md) — how to
  contribute and the contribution licensing terms.
- [`SECURITY.md`](../SECURITY.md) — supported versions and vulnerability
  reporting.
- [`CHANGELOG.md`](../CHANGELOG.md) — notable changes per release.
- [`LICENSE`](../LICENSE) and [`NOTICE`](../NOTICE) — Apache 2.0 license and
  attribution.
