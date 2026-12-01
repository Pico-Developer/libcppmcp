# Contributing to Native MCP C++ Framework

Thank you for your interest in contributing to `libCppMcp`. This project is a C++17 framework for building Model Context Protocol (MCP) servers and asynchronous MCP clients across Windows, Linux, macOS, and AOSP.

## Before you start

Please read the following project files first:

- [README.md](README.md) for the project overview, supported platforms, repository layout, and quick-start commands.
- [SECURITY.md](SECURITY.md) for private vulnerability reporting. Do not open public issues or pull requests for security vulnerabilities.
- [CLA.md](CLA.md) for the contribution licensing terms contributors certify when submitting work.
- [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party dependency attribution and redistribution notes.
- [Todo.md](Todo.md) for current protocol-compliance and follow-up items.

## Development setup

This repository builds with CMake and C++17. The main development entry points are:

```bash
./build.sh --component library
./build.sh --component examples --release-only host
./build.sh --component docs
```

For a full local validation run, use:

```bash
./build.sh
./test.sh --mode automated
```

`build.sh` can install supported missing tools interactively. In unattended environments, use `--install-missing` to approve supported installations or `--no-install-missing` to fail immediately when a tool is missing.

## Code style

Before sending a change, run the formatter and style gate:

```bash
./scripts/format.sh
./check_style.sh
```

The style gate enforces clang-format, clang-tidy, and project conventions for first-party C++ sources. Keep changes consistent with the existing code organization and avoid committing generated build outputs under `build/` or `out/`.

## Tests

Choose the narrowest validation that covers your change, then expand as needed:

```bash
./build.sh --component library --release-only host
ctest --test-dir build/targets/<platform>-<arch>-release
./test.sh --mode automated
```

Changes to protocol handling should include schema-backed or fixture coverage under `tests/`. Changes to examples should build and smoke-test the affected example. Documentation-only changes should at least run `./build.sh --component docs` when Doxygen output is affected.

## Documentation

Update documentation together with behavior changes. Useful locations include:

- `docs/server/user/` and `docs/client/user/` for user-facing tutorials.
- `docs/server/contributor/` and `docs/client/contributor/` for internal architecture notes.
- `README.md` for high-level workflow, compatibility, or repository-layout changes.
- `CHANGELOG.md` for notable user-visible changes.

If you regenerate Doxygen output, make sure the generated files correspond to the current source tree.

## Pull request checklist

Before opening a pull request, please verify that:

- You have read and can certify the contribution licensing terms in [CLA.md](CLA.md).
- The change is focused and does not include unrelated formatting, generated artifacts, or local environment files.
- Relevant tests or build commands pass locally, or the pull request explains why they were not run.
- Public APIs, behavior changes, and compatibility notes are documented.
- New files use the project license convention where appropriate.
- Third-party code, generated content, and copied assets have compatible licenses and are reflected in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) when needed.
- No secrets, credentials, private endpoints, or confidential data are included in code, tests, logs, fixtures, or generated documentation.

## Security-sensitive changes

This project includes authentication, authorization, request-state protection, transport validation, shell-example, and rate-limiting code. For changes in these areas, include focused tests and document the security model clearly. Never commit real credentials, tokens, private keys, production URLs, or exploit payloads.

## Reporting vulnerabilities

Please follow [SECURITY.md](SECURITY.md) and report suspected vulnerabilities privately. Public reports that include exploit details or secrets may put users at risk.
