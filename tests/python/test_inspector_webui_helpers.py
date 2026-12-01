# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Unit tests for Inspector Web UI runner helper functions.

These tests cover only the pure helper logic; the interactive runner script
lives at scripts/inspector_webui_runner.py.
"""

from __future__ import annotations

import socket
from pathlib import Path

import pytest

from scripts import inspector_webui_runner


def test_port_is_free_roundtrip() -> None:
    """Sanity-check the port availability helpers used by the Web UI runner."""
    port = inspector_webui_runner._pick_free_port()
    assert inspector_webui_runner._port_is_free(port)

    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("127.0.0.1", port))
        s.listen(1)
        assert not inspector_webui_runner._port_is_free(port)
    finally:
        s.close()


def test_stdio_launch_uses_modern_config_and_inspector_v2_environment(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Launch the Web UI through its v2 config interface."""

    config_path = tmp_path / "stdio.json"
    config_path.write_text("{}\n", encoding="utf-8")
    captured: dict[str, object] = {}
    process = object()

    def fake_spawn(
        command: list[str],
        name: str,
        log: inspector_webui_runner._ProcLog,
        env: dict[str, str] | None = None,
    ) -> object:
        captured["command"] = command
        captured["name"] = name
        captured["log"] = log
        captured["env"] = env
        return process

    monkeypatch.setattr(inspector_webui_runner, "_spawn_and_tee", fake_spawn)

    returned_process, _log = (
        inspector_webui_runner._launch_inspector_for_stdio(
            "/tmp/mcp-inspector",
            "/tmp/mcp-server",
            str(config_path),
            client_port=7100,
            sandbox_port=7101,
            token="test-token",
        )
    )

    assert returned_process is process
    assert captured["command"] == [
        "/tmp/mcp-inspector",
        "--web",
        "--config",
        str(config_path),
    ]
    environment = captured["env"]
    assert isinstance(environment, dict)
    assert environment["HOST"] == "127.0.0.1"
    assert environment["CLIENT_PORT"] == "7100"
    assert environment["MCP_SANDBOX_PORT"] == "7101"
    assert environment["MCP_INSPECTOR_API_TOKEN"] == "test-token"
    assert environment["MCP_AUTO_OPEN_ENABLED"] == "false"


def test_http_launch_uses_modern_config_and_inspector_v2_environment(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    """Launch HTTP inspection through the same read-only modern config."""

    config_path = tmp_path / "http.json"
    config_path.write_text("{}\n", encoding="utf-8")
    captured: dict[str, object] = {}
    process = object()

    def fake_spawn(
        command: list[str],
        name: str,
        log: inspector_webui_runner._ProcLog,
        env: dict[str, str] | None = None,
    ) -> object:
        captured["command"] = command
        captured["name"] = name
        captured["log"] = log
        captured["env"] = env
        return process

    monkeypatch.setattr(inspector_webui_runner, "_spawn_and_tee", fake_spawn)

    returned_process, _log = (
        inspector_webui_runner._launch_inspector_for_http(
            "/tmp/mcp-inspector",
            "http://127.0.0.1:8123/mcp",
            str(config_path),
            client_port=7200,
            sandbox_port=7201,
            token="test-token",
        )
    )

    assert returned_process is process
    assert captured["command"] == [
        "/tmp/mcp-inspector",
        "--web",
        "--config",
        str(config_path),
    ]
    environment = captured["env"]
    assert isinstance(environment, dict)
    assert environment["HOST"] == "127.0.0.1"
    assert environment["CLIENT_PORT"] == "7200"
    assert environment["MCP_SANDBOX_PORT"] == "7201"
    assert environment["MCP_INSPECTOR_API_TOKEN"] == "test-token"


def test_process_log_parses_inspector_v2_banner() -> None:
    """Capture the Inspector 2 Web URL and API token from its banner."""

    log = inspector_webui_runner._ProcLog()
    log.add_line("MCP Inspector Web is up and running at:")
    log.add_line(
        "http://localhost:6274?MCP_INSPECTOR_API_TOKEN=browser-token"
    )
    log.add_line("Auth token: aabbcc")

    assert log.ui_url == (
        "http://localhost:6274?MCP_INSPECTOR_API_TOKEN=browser-token"
    )
    assert log.session_token == "aabbcc"
