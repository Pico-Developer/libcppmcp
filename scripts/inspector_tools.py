#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Locate or consent-install the official MCP Inspector executable.

Shared resolver used by test.sh and the inspector runners. Searches
MCP_INSPECTOR_BIN, PATH, project/user installs, and the npm cache for the
pinned Inspector version, and only downloads it after explicit consent
(--yes / --auto-accept). Older Inspector versions are rejected because they
use the removed initialize handshake.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


PACKAGE_NAME = "@modelcontextprotocol/inspector"
PACKAGE_VERSION = "2.0.0"
PACKAGE_SPEC = f"{PACKAGE_NAME}@{PACKAGE_VERSION}"
MINIMUM_NODE_VERSION = (22, 19, 0)
SERVER_NAME = "cppmcp-test-server"


class InspectorUnavailable(RuntimeError):
    """Raised when Inspector cannot be resolved or installed."""


def repository_root() -> Path:
    """Return the repository root containing this helper."""

    return Path(__file__).resolve().parents[1]


def install_root() -> Path:
    """Return the user-writable Inspector installation prefix."""

    configured = os.environ.get("MCP_INSPECTOR_INSTALL_DIR")
    if configured:
        return Path(configured).expanduser()
    cache_root = Path(
        os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache"))
    ).expanduser()
    return cache_root / "libCppMcp" / "inspector"


def _write_private_config(path: Path, config: dict[str, object]) -> None:
    """Write an Inspector configuration readable only by the current user."""

    path.write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
    path.chmod(0o600)


def write_stdio_config(
    path: Path,
    command: str,
    arguments: list[str] | tuple[str, ...],
    *,
    server_name: str = SERVER_NAME,
    working_directory: str = "",
    environment: dict[str, str] | None = None,
) -> None:
    """Write an Inspector config pinned to modern MCP over stdio."""

    server = {
        "type": "stdio",
        "command": command,
        "args": list(arguments),
        "protocolEra": "modern",
    }
    if working_directory:
        server["cwd"] = working_directory
    if environment:
        server["env"] = dict(environment)
    config = {
        "mcpServers": {
            server_name: server,
        }
    }
    _write_private_config(path, config)


def write_http_config(
    path: Path,
    server_url: str,
    *,
    server_name: str = SERVER_NAME,
    headers: dict[str, str] | None = None,
) -> None:
    """Write an Inspector config pinned to modern MCP over HTTP."""

    server = {
        "type": "streamable-http",
        "url": server_url,
        "protocolEra": "modern",
    }
    if headers:
        server["headers"] = dict(headers)
    config = {
        "mcpServers": {
            server_name: server,
        }
    }
    _write_private_config(path, config)


def _executable_names() -> tuple[str, ...]:
    if os.name == "nt":
        return ("mcp-inspector.cmd", "mcp-inspector.exe", "mcp-inspector.bat")
    return ("mcp-inspector",)


def _is_executable(path: Path) -> bool:
    """Return whether `path` can be launched on this platform."""

    return path.is_file() and (os.name == "nt" or os.access(path, os.X_OK))


def _prefix_executable(prefix: Path) -> Path | None:
    bin_dir = prefix / "node_modules" / ".bin"
    for name in _executable_names():
        candidate = bin_dir / name
        if _is_executable(candidate):
            return candidate.resolve()
    return None


def _valid_explicit_executable(value: str) -> Path | None:
    expanded = Path(value).expanduser()
    if _is_executable(expanded):
        return expanded.resolve()
    resolved = shutil.which(value)
    return Path(resolved).resolve() if resolved else None


def _package_manifest(executable: Path) -> Path | None:
    """Return the Inspector package manifest associated with `executable`."""

    candidates: list[Path] = []
    resolved = executable.resolve()
    for parent in (resolved.parent, *resolved.parents):
        candidates.append(parent / "package.json")

    if executable.parent.name == ".bin":
        candidates.append(
            executable.parent.parent
            / "@modelcontextprotocol"
            / "inspector"
            / "package.json"
        )

    for candidate in candidates:
        if not candidate.is_file():
            continue
        try:
            package = json.loads(candidate.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            continue
        if package.get("name") == PACKAGE_NAME:
            return candidate
    return None


def inspector_version(executable: Path) -> str | None:
    """Return the package version for an Inspector executable."""

    manifest = _package_manifest(executable)
    if manifest is None:
        return None
    try:
        package = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    version = package.get("version")
    return version if isinstance(version, str) else None


def is_compatible_inspector(executable: Path) -> bool:
    """Return whether `executable` is the supported Inspector release."""

    return inspector_version(executable) == PACKAGE_VERSION


def _cached_npx_executables() -> list[Path]:
    npm_cache = Path(os.environ.get("npm_config_cache", str(Path.home() / ".npm")))
    npx_root = npm_cache.expanduser() / "_npx"
    if not npx_root.is_dir():
        return []

    candidates: list[Path] = []
    for package_file in npx_root.glob(
        "*/node_modules/@modelcontextprotocol/inspector/package.json"
    ):
        try:
            package = json.loads(package_file.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            continue
        if package.get("name") != PACKAGE_NAME:
            continue
        executable = _prefix_executable(package_file.parents[3])
        if executable is not None:
            candidates.append(executable)
    candidates.sort(key=lambda path: path.stat().st_mtime, reverse=True)
    return candidates


def _candidate_executables() -> list[Path]:
    """Return available Inspector executables in resolution priority order."""

    candidates: list[Path] = []
    explicit = os.environ.get("MCP_INSPECTOR_BIN")
    if explicit:
        executable = _valid_explicit_executable(explicit)
        if executable is not None:
            candidates.append(executable)

    on_path = shutil.which("mcp-inspector")
    if on_path:
        candidates.append(Path(on_path).resolve())

    for prefix in (repository_root(), install_root()):
        executable = _prefix_executable(prefix)
        if executable is not None:
            candidates.append(executable)

    candidates.extend(_cached_npx_executables())

    unique: list[Path] = []
    seen: set[Path] = set()
    for candidate in candidates:
        resolved = candidate.resolve()
        if resolved in seen:
            continue
        seen.add(resolved)
        unique.append(resolved)
    return unique


def resolve_inspector() -> Path | None:
    """Return an installed compatible Inspector without downloading."""

    for executable in _candidate_executables():
        if is_compatible_inspector(executable):
            return executable
    return None


def _parse_runtime_version(value: str) -> tuple[int, int, int] | None:
    """Parse a `major.minor.patch` runtime version."""

    text = value.strip().removeprefix("v")
    parts = text.split(".")
    if len(parts) != 3 or not all(part.isdigit() for part in parts):
        return None
    return int(parts[0]), int(parts[1]), int(parts[2])


def _require_compatible_node(node: str) -> None:
    """Raise when Node.js is too old for the pinned Inspector."""

    result = subprocess.run(
        [node, "--version"],
        check=False,
        capture_output=True,
        text=True,
    )
    version = _parse_runtime_version(result.stdout)
    if result.returncode != 0 or version is None:
        raise InspectorUnavailable("could not determine the Node.js version")
    if version < MINIMUM_NODE_VERSION:
        required = ".".join(str(part) for part in MINIMUM_NODE_VERSION)
        raise InspectorUnavailable(
            f"{PACKAGE_SPEC} requires Node.js {required} or newer; "
            f"found {result.stdout.strip()}"
        )


def install_inspector() -> Path:
    """Download Inspector with npm into the user cache and return its binary."""

    npm = shutil.which("npm")
    node = shutil.which("node")
    if node is None or npm is None:
        raise InspectorUnavailable(
            "Node.js and npm are required to download MCP Inspector"
        )
    _require_compatible_node(node)

    destination = install_root()
    destination.mkdir(parents=True, exist_ok=True)
    command = [
        npm,
        "install",
        "--prefix",
        str(destination),
        "--no-audit",
        "--no-fund",
        "--save=false",
        PACKAGE_SPEC,
    ]
    print(
        f"Inspector: downloading {PACKAGE_SPEC} into {destination}",
        file=sys.stderr,
    )
    try:
        subprocess.run(command, check=True, stdout=sys.stderr)
    except subprocess.CalledProcessError as error:
        raise InspectorUnavailable(
            f"npm failed to install {PACKAGE_NAME} (exit {error.returncode})"
        ) from error

    executable = _prefix_executable(destination)
    if executable is None:
        raise InspectorUnavailable(
            f"npm completed but mcp-inspector was not found under {destination}"
        )
    if not is_compatible_inspector(executable):
        installed_version = inspector_version(executable) or "unknown"
        raise InspectorUnavailable(
            f"npm installed incompatible Inspector {installed_version}; "
            f"required {PACKAGE_VERSION}"
        )
    return executable


def ensure_inspector(
    *,
    auto_accept: bool = False,
    allow_prompt: bool = False,
) -> Path:
    """Resolve Inspector, optionally prompting before a cached user install."""

    existing = resolve_inspector()
    if existing is not None:
        node = shutil.which("node")
        if node is None:
            raise InspectorUnavailable(
                "Node.js is required to run MCP Inspector"
            )
        _require_compatible_node(node)
        return existing

    approved = auto_accept
    if not approved and allow_prompt and sys.stdin.isatty():
        destination = install_root()
        print(
            f"MCP Inspector {PACKAGE_VERSION} is not available. "
            f"Download {PACKAGE_SPEC} "
            f"to {destination} and run it? [y/N] ",
            end="",
            file=sys.stderr,
            flush=True,
        )
        answer = input().strip()
        approved = answer.lower() in {"y", "yes"}

    if not approved:
        raise InspectorUnavailable(
            f"MCP Inspector {PACKAGE_VERSION} is not installed or cached. "
            "Re-run with --yes (or --auto-accept) to approve the npm download"
        )
    return install_inspector()


def _parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Locate or consent-install MCP Inspector"
    )
    parser.add_argument(
        "action",
        choices=("resolve", "ensure", "install"),
        nargs="?",
        default="ensure",
    )
    parser.add_argument(
        "--yes",
        "--auto-accept",
        action="store_true",
        dest="auto_accept",
        help="Approve an npm download without prompting",
    )
    parser.add_argument(
        "--no-prompt",
        action="store_true",
        help="Fail instead of asking for download consent",
    )
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    """Command-line entry point used by test.sh."""

    args = _parse_args(argv)
    try:
        if args.action == "resolve":
            executable = resolve_inspector()
            if executable is None:
                return 1
        elif args.action == "install":
            if not args.auto_accept:
                raise InspectorUnavailable(
                    "install requires --yes/--auto-accept"
                )
            executable = install_inspector()
        else:
            executable = ensure_inspector(
                auto_accept=args.auto_accept,
                allow_prompt=not args.no_prompt,
            )
    except InspectorUnavailable as error:
        print(f"Inspector: {error}", file=sys.stderr)
        return 1

    print(executable)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
