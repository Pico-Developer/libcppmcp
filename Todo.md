# Release checklist

`libCppMcp` server and client, targeting MCP 2026-07-28.
Supported platforms: Windows, Linux, macOS, and AOSP.
Compatibility policy: stable public API under SemVer from 1.0.0; breaking
changes require a major version bump.

There is no open implementation work. This file holds only the gates to rerun
before tagging a release; record only failures as new, actionable items.

## Release gates

```bash
! rg -n "jsoncons" libCppMcp/include
./check_style.sh --component all --no-install-missing
./build.sh --component all --release-only host --no-install-missing
ctest --test-dir build/targets/<host>-<arch>-release --output-on-failure
MCP_SPEC_ROOT=~/develop/modelcontextprotocol ./test.sh --mode automated
./build.sh --component docs --no-install-missing
git diff --check
```

The schema suite must run against
`~/develop/modelcontextprotocol/schema/2026-07-28/schema.json`, or the checkout
specified by `MCP_SPEC_ROOT`. The three Inspector modes are intentionally
external/manual and are not part of `--mode automated`.

Cross-platform release validation must also cover the package consumer and
examples on Windows x64, Linux x64/arm64, macOS x64/arm64, and AOSP
arm64-v8a. See [`docs/platforms.md`](docs/platforms.md).
