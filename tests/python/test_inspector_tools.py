# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Tests for consent-based MCP Inspector discovery and installation."""

from __future__ import annotations

import json
import os
from pathlib import Path
import stat
import subprocess
import sys

import pytest

from scripts import inspector_tools


ROOT = Path(__file__).resolve().parents[2]
INSPECTOR_TOOLS = ROOT / "scripts" / "inspector_tools.py"
INSPECTOR_LAUNCHER = ROOT / "scripts" / "start_inspector.sh"
TEST_SCRIPT = ROOT / "test.sh"


def _make_executable(path: Path) -> Path:
    """Create an executable placeholder and return it."""

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return path


def _make_inspector_package(
    root: Path,
    version: str,
) -> Path:
    """Create a minimal Inspector package tree and return its executable."""

    package_root = (
        root / "node_modules" / "@modelcontextprotocol" / "inspector"
    )
    executable = _make_executable(
        package_root / "clients" / "launcher" / "build" / "index.js"
    )
    (package_root / "package.json").write_text(
        json.dumps(
            {
                "name": inspector_tools.PACKAGE_NAME,
                "version": version,
            }
        ),
        encoding="utf-8",
    )
    return executable


def _make_capturing_inspector(root: Path) -> Path:
    """Create a compatible Inspector that copies its received config."""

    executable = _make_inspector_package(
        root,
        inspector_tools.PACKAGE_VERSION,
    )
    executable.write_text(
        "\n".join(
            (
                "#!/bin/sh",
                'while [ "$#" -gt 0 ]; do',
                '  if [ "$1" = "--config" ]; then',
                "    shift",
                '    cp "$1" "$CAPTURE_CONFIG"',
                "  fi",
                "  shift",
                "done",
                'printf "%s" "${MCP_AUTO_OPEN_ENABLED:-}" >"$CAPTURE_OPEN"',
                (
                    'printf "%s %s %s" "${CLIENT_PORT:-}" '
                    '"${MCP_SANDBOX_PORT:-}" "${HOST:-}" >"$CAPTURE_PORTS"'
                ),
                "",
            )
        ),
        encoding="utf-8",
    )
    executable.chmod(executable.stat().st_mode | stat.S_IXUSR)
    return executable


def _launcher_environment(
    tmp_path: Path,
    inspector: Path,
    capture_config: Path,
    capture_open: Path,
    capture_ports: Path,
) -> dict[str, str]:
    """Return an environment that satisfies Inspector's Node.js gate."""

    fake_bin = tmp_path / "bin"
    node = _make_executable(fake_bin / "node")
    node.write_text("#!/bin/sh\nprintf 'v22.19.0\\n'\n", encoding="utf-8")
    environment = os.environ.copy()
    environment.update(
        {
            "MCP_INSPECTOR_BIN": str(inspector),
            "CAPTURE_CONFIG": str(capture_config),
            "CAPTURE_OPEN": str(capture_open),
            "CAPTURE_PORTS": str(capture_ports),
            "PATH": f"{fake_bin}{os.pathsep}{environment['PATH']}",
        }
    )
    return environment


def test_explicit_inspector_executable_takes_precedence(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Honor a compatible MCP_INSPECTOR_BIN before other candidates."""

    executable = _make_inspector_package(
        tmp_path / "explicit",
        inspector_tools.PACKAGE_VERSION,
    )
    monkeypatch.setenv("MCP_INSPECTOR_BIN", str(executable))
    monkeypatch.setattr(
        inspector_tools.shutil,
        "which",
        lambda _name: None,
    )
    monkeypatch.setattr(inspector_tools, "_cached_npx_executables", list)

    assert inspector_tools.resolve_inspector() == executable.resolve()


def test_incompatible_global_inspector_is_ignored(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Never select an old Inspector that uses the initialize handshake."""

    old_inspector = _make_inspector_package(tmp_path / "old", "0.21.1")
    compatible = _make_inspector_package(
        tmp_path / "compatible",
        inspector_tools.PACKAGE_VERSION,
    )
    monkeypatch.delenv("MCP_INSPECTOR_BIN", raising=False)
    monkeypatch.setattr(
        inspector_tools.shutil,
        "which",
        lambda name: str(old_inspector) if name == "mcp-inspector" else None,
    )
    monkeypatch.setattr(
        inspector_tools,
        "repository_root",
        lambda: tmp_path / "repository",
    )
    monkeypatch.setattr(
        inspector_tools,
        "install_root",
        lambda: tmp_path / "install",
    )
    monkeypatch.setattr(
        inspector_tools,
        "_cached_npx_executables",
        lambda: [compatible],
    )

    assert inspector_tools.resolve_inspector() == compatible.resolve()


def test_only_incompatible_inspector_is_reported_missing(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Treat an old Inspector as unavailable so consent can install v2."""

    old_inspector = _make_inspector_package(tmp_path / "old", "0.21.1")
    monkeypatch.delenv("MCP_INSPECTOR_BIN", raising=False)
    monkeypatch.setattr(
        inspector_tools,
        "_candidate_executables",
        lambda: [old_inspector],
    )

    assert inspector_tools.resolve_inspector() is None


def test_generated_stdio_config_pins_modern_protocol(tmp_path: Path) -> None:
    """Pin Inspector stdio connections to MCP 2026-07-28."""

    config_path = tmp_path / "stdio.json"
    inspector_tools.write_stdio_config(
        config_path,
        "/tmp/mcp-server",
        ["--stdio"],
    )

    config = json.loads(config_path.read_text(encoding="utf-8"))
    server = config["mcpServers"][inspector_tools.SERVER_NAME]
    assert server == {
        "type": "stdio",
        "command": "/tmp/mcp-server",
        "args": ["--stdio"],
        "protocolEra": "modern",
    }
    if os.name != "nt":
        assert stat.S_IMODE(config_path.stat().st_mode) == 0o600


def test_generated_stdio_config_accepts_interactive_launcher_options(
    tmp_path: Path,
) -> None:
    """Preserve safe argument, cwd, environment, and display-name values."""

    config_path = tmp_path / "stdio-options.json"
    inspector_tools.write_stdio_config(
        config_path,
        "/tmp/server with spaces",
        ["--stdio", "argument with spaces"],
        server_name="my local server",
        working_directory="/tmp/work area",
        environment={"DEMO": "value with spaces"},
    )

    config = json.loads(config_path.read_text(encoding="utf-8"))
    assert config["mcpServers"]["my local server"] == {
        "type": "stdio",
        "command": "/tmp/server with spaces",
        "args": ["--stdio", "argument with spaces"],
        "protocolEra": "modern",
        "cwd": "/tmp/work area",
        "env": {"DEMO": "value with spaces"},
    }


def test_generated_http_config_pins_modern_protocol(tmp_path: Path) -> None:
    """Pin Inspector HTTP connections to MCP 2026-07-28."""

    config_path = tmp_path / "http.json"
    inspector_tools.write_http_config(config_path, "http://127.0.0.1:8123/mcp")

    config = json.loads(config_path.read_text(encoding="utf-8"))
    server = config["mcpServers"][inspector_tools.SERVER_NAME]
    assert server == {
        "type": "streamable-http",
        "url": "http://127.0.0.1:8123/mcp",
        "protocolEra": "modern",
    }


def test_generated_http_config_accepts_headers_and_custom_name(
    tmp_path: Path,
) -> None:
    """Preserve optional HTTP authentication and application headers."""

    config_path = tmp_path / "http-headers.json"
    inspector_tools.write_http_config(
        config_path,
        "https://example.test/mcp",
        server_name="remote server",
        headers={
            "Authorization": "Bearer secret",
            "X-Workspace": "demo",
        },
    )

    config = json.loads(config_path.read_text(encoding="utf-8"))
    assert config["mcpServers"]["remote server"] == {
        "type": "streamable-http",
        "url": "https://example.test/mcp",
        "protocolEra": "modern",
        "headers": {
            "Authorization": "Bearer secret",
            "X-Workspace": "demo",
        },
    }


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell launcher test")
def test_interactive_launcher_builds_stdio_config(tmp_path: Path) -> None:
    """Collect stdio details without flattening arguments into a shell string."""

    captured_config = tmp_path / "captured-stdio.json"
    captured_open = tmp_path / "captured-stdio-open"
    captured_ports = tmp_path / "captured-stdio-ports"
    inspector = _make_capturing_inspector(tmp_path / "inspector")
    environment = _launcher_environment(
        tmp_path,
        inspector,
        captured_config,
        captured_open,
        captured_ports,
    )
    result = subprocess.run(
        [str(INSPECTOR_LAUNCHER), "--no-open-browser"],
        cwd=ROOT,
        env=environment,
        input="\n".join(
            (
                "1",
                "local server",
                "/bin/echo",
                "--stdio",
                "argument with spaces",
                "",
                "/tmp",
                "DEMO=value with spaces",
                "",
                "",
            )
        ),
        check=False,
        capture_output=True,
        text=True,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    config = json.loads(captured_config.read_text(encoding="utf-8"))
    assert config["mcpServers"]["local server"] == {
        "type": "stdio",
        "command": "/bin/echo",
        "args": ["--stdio", "argument with spaces"],
        "protocolEra": "modern",
        "cwd": "/tmp",
        "env": {"DEMO": "value with spaces"},
    }
    assert captured_open.read_text(encoding="utf-8") == "false"
    client_port, sandbox_port, host = captured_ports.read_text(
        encoding="utf-8"
    ).split()
    assert host == "127.0.0.1"
    assert client_port != sandbox_port
    assert client_port not in {"6274", "6277"}
    assert sandbox_port not in {"6274", "6277"}


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell launcher test")
def test_interactive_launcher_builds_http_config(tmp_path: Path) -> None:
    """Collect an existing HTTP endpoint and optional request headers."""

    captured_config = tmp_path / "captured-http.json"
    captured_open = tmp_path / "captured-http-open"
    captured_ports = tmp_path / "captured-http-ports"
    inspector = _make_capturing_inspector(tmp_path / "inspector")
    environment = _launcher_environment(
        tmp_path,
        inspector,
        captured_config,
        captured_open,
        captured_ports,
    )
    result = subprocess.run(
        [str(INSPECTOR_LAUNCHER)],
        cwd=ROOT,
        env=environment,
        input="\n".join(
            (
                "2",
                "remote server",
                "http://127.0.0.1:9123/mcp",
                "Authorization: Bearer secret token",
                "X-Test: value with spaces",
                "",
                "",
            )
        ),
        check=False,
        capture_output=True,
        text=True,
    )

    assert result.returncode == 0, result.stdout + result.stderr
    config = json.loads(captured_config.read_text(encoding="utf-8"))
    assert config["mcpServers"]["remote server"] == {
        "type": "streamable-http",
        "url": "http://127.0.0.1:9123/mcp",
        "protocolEra": "modern",
        "headers": {
            "Authorization": "Bearer secret token",
            "X-Test": "value with spaces",
        },
    }
    assert captured_open.read_text(encoding="utf-8") == "true"
    client_port, sandbox_port, host = captured_ports.read_text(
        encoding="utf-8"
    ).split()
    assert host == "127.0.0.1"
    assert client_port != sandbox_port
    assert client_port not in {"6274", "6277"}
    assert sandbox_port not in {"6274", "6277"}


@pytest.mark.parametrize(
    ("value", "expected"),
    [
        ("v22.19.0\n", (22, 19, 0)),
        ("24.13.0", (24, 13, 0)),
        ("v22.19", None),
        ("unknown", None),
    ],
)
def test_parse_runtime_version(
    value: str,
    expected: tuple[int, int, int] | None,
) -> None:
    """Parse Node.js versions used by the Inspector compatibility gate."""

    assert inspector_tools._parse_runtime_version(value) == expected


def test_missing_inspector_is_rejected_without_consent(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Never install Inspector unless the user has approved the download."""

    monkeypatch.setattr(inspector_tools, "resolve_inspector", lambda: None)

    with pytest.raises(inspector_tools.InspectorUnavailable, match="--yes"):
        inspector_tools.ensure_inspector(auto_accept=False, allow_prompt=False)


def test_cached_inspector_requires_compatible_node(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Validate Node.js before returning an already-installed Inspector."""

    installed = _make_inspector_package(
        tmp_path / "installed",
        inspector_tools.PACKAGE_VERSION,
    )
    checked: list[str] = []
    monkeypatch.setattr(
        inspector_tools,
        "resolve_inspector",
        lambda: installed,
    )
    monkeypatch.setattr(
        inspector_tools.shutil,
        "which",
        lambda name: "/fake/node" if name == "node" else None,
    )
    monkeypatch.setattr(
        inspector_tools,
        "_require_compatible_node",
        checked.append,
    )

    assert inspector_tools.ensure_inspector(allow_prompt=False) == installed
    assert checked == ["/fake/node"]


def test_auto_accept_installs_missing_inspector(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Install once when command-line auto-accept is enabled."""

    installed = _make_executable(tmp_path / "installed-inspector")
    monkeypatch.setattr(inspector_tools, "resolve_inspector", lambda: None)
    monkeypatch.setattr(inspector_tools, "install_inspector", lambda: installed)

    assert (
        inspector_tools.ensure_inspector(
            auto_accept=True,
            allow_prompt=False,
        )
        == installed
    )


def test_prompt_acceptance_installs_missing_inspector(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Install after an interactive user explicitly answers yes."""

    installed = _make_executable(tmp_path / "installed-inspector")
    monkeypatch.setattr(inspector_tools, "resolve_inspector", lambda: None)
    monkeypatch.setattr(inspector_tools, "install_inspector", lambda: installed)
    monkeypatch.setattr(inspector_tools.sys.stdin, "isatty", lambda: True)
    monkeypatch.setattr("builtins.input", lambda: "yes")

    assert inspector_tools.ensure_inspector(allow_prompt=True) == installed


def test_install_uses_pinned_inspector_release(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Install the tested Inspector release instead of an unpinned latest."""

    destination = tmp_path / "install"
    installed = _make_inspector_package(
        destination,
        inspector_tools.PACKAGE_VERSION,
    )
    commands: list[list[str]] = []

    def fake_which(name: str) -> str | None:
        if name == "node":
            return "/fake/node"
        if name == "npm":
            return "/fake/npm"
        return None

    def fake_run(
        command: list[str],
        **_kwargs: object,
    ) -> subprocess.CompletedProcess[str]:
        commands.append(command)
        if command == ["/fake/node", "--version"]:
            return subprocess.CompletedProcess(command, 0, "v24.0.0\n", "")
        return subprocess.CompletedProcess(command, 0, "", "")

    monkeypatch.setattr(inspector_tools, "install_root", lambda: destination)
    monkeypatch.setattr(inspector_tools.shutil, "which", fake_which)
    monkeypatch.setattr(inspector_tools.subprocess, "run", fake_run)
    monkeypatch.setattr(
        inspector_tools,
        "_prefix_executable",
        lambda prefix: installed if prefix == destination else None,
    )

    assert inspector_tools.install_inspector() == installed
    npm_command = commands[-1]
    assert npm_command[-1] == inspector_tools.PACKAGE_SPEC


def test_old_node_version_rejected(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Explain the Node.js minimum before attempting an npm install."""

    monkeypatch.setattr(
        inspector_tools.subprocess,
        "run",
        lambda *_args, **_kwargs: subprocess.CompletedProcess(
            [],
            0,
            "v22.18.0\n",
            "",
        ),
    )

    with pytest.raises(
        inspector_tools.InspectorUnavailable,
        match="Node.js 22.19.0 or newer",
    ):
        inspector_tools._require_compatible_node("/fake/node")


def test_cli_no_prompt_fails_without_downloading(tmp_path: Path) -> None:
    """The resolver CLI must fail cleanly in unattended mode."""

    environment = os.environ.copy()
    environment.update(
        {
            "HOME": str(tmp_path),
            "PATH": "",
            "MCP_INSPECTOR_INSTALL_DIR": str(tmp_path / "install"),
            "npm_config_cache": str(tmp_path / "npm-cache"),
        }
    )
    environment.pop("MCP_INSPECTOR_BIN", None)
    result = subprocess.run(
        [
            sys.executable,
            str(INSPECTOR_TOOLS),
            "ensure",
            "--no-prompt",
        ],
        cwd=ROOT,
        env=environment,
        check=False,
        capture_output=True,
        text=True,
    )

    assert result.returncode == 1
    assert "Re-run with --yes" in result.stderr
    assert not (tmp_path / "install").exists()


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell integration test")
@pytest.mark.parametrize("approval_flag", ("--yes", "--auto-accept"))
def test_test_script_forwards_command_line_approval(
    approval_flag: str,
    tmp_path: Path,
) -> None:
    """Forward either auto-accept spelling to the Inspector resolver."""

    from _harness.artifacts import (
        native_architecture_name,
        native_platform_name,
    )

    output_root = tmp_path / "out"
    binary_dir = (
        output_root
        / native_platform_name()
        / native_architecture_name()
        / "release"
        / "bin"
    )
    _make_executable(binary_dir / "mcp_bash_server")

    fake_inspector = _make_executable(tmp_path / "mcp-inspector")
    invocation_log = tmp_path / "python-invocations.log"
    fake_python = _make_executable(tmp_path / "bin" / "python3")
    fake_python.write_text(
        "#!/bin/sh\n"
        'printf "%s\\n" "$*" >> "$PYTHON_INVOCATION_LOG"\n'
        'if [ "$1" = "scripts/inspector_tools.py" ]; then\n'
        '  printf "%s\\n" "$FAKE_INSPECTOR_BIN"\n'
        "fi\n",
        encoding="utf-8",
    )

    environment = os.environ.copy()
    environment.update(
        {
            "FAKE_INSPECTOR_BIN": str(fake_inspector),
            "OUT_DIR": str(output_root),
            "PATH": f"{fake_python.parent}{os.pathsep}{environment['PATH']}",
            "PYTHON_INVOCATION_LOG": str(invocation_log),
        }
    )
    result = subprocess.run(
        [
            str(TEST_SCRIPT),
            "--mode",
            "inspector",
            "--inspector-transport",
            "stdio",
            "--inspector-run",
            "automated",
            approval_flag,
        ],
        cwd=ROOT,
        env=environment,
        check=False,
        capture_output=True,
        text=True,
    )

    assert result.returncode == 0, result.stderr
    assert "mcp_test_server" not in result.stderr
    assert "scripts/inspector_tools.py ensure --yes" in invocation_log.read_text(
        encoding="utf-8"
    )
