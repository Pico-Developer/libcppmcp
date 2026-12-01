#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""End-to-end tests for the C++ MCP client (`libCppMcp` + `testMcpClient`).

This suite validates that the client can:
- connect via stdio (spawning a server process)
- connect via Streamable HTTP (POST-only; JSON or request-scoped SSE responses)
- complete a broad MCP feature workflow against `testMcpServer`
"""

from __future__ import annotations

import json
import os
import socket
import subprocess
import time

import pytest

from _harness import native_binary, pick_free_port


def _default_client_bin() -> str:
    return str(native_binary("mcp_test_client"))


def _default_test_server_bin() -> str:
    return str(native_binary("mcp_test_server"))


CLIENT_BIN = _default_client_bin()
TEST_SERVER_BIN = _default_test_server_bin()


def _wait_listening(port: int, timeout_s: float = 3.0) -> None:
    deadline = time.time() + timeout_s
    last_err: Exception | None = None
    while time.time() < deadline:
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=0.5)
            s.close()
            return
        except Exception as e:
            last_err = e
            time.sleep(0.05)
    raise RuntimeError(f"server did not become reachable on 127.0.0.1:{port}: {last_err}")


def _require_bins() -> tuple[str, str]:
    client_bin = os.path.abspath(os.environ.get("MCP_TEST_CLIENT_BIN", CLIENT_BIN))
    server_bin = os.path.abspath(os.environ.get("MCP_TEST_SERVER_BIN", TEST_SERVER_BIN))
    if not os.path.exists(client_bin):
        pytest.skip(f"mcp_test_client binary not found: {client_bin}")
    if not os.path.exists(server_bin):
        pytest.skip(f"mcp_test_server binary not found: {server_bin}")
    return client_bin, server_bin


def _run_client(args: list[str], timeout_s: float = 60.0) -> dict:
    p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=timeout_s)
    if p.returncode != 0:
        raise AssertionError(f"client failed (exit {p.returncode}).\nSTDERR:\n{p.stderr}\nSTDOUT:\n{p.stdout}")
    out = p.stdout.strip()
    assert out, "client produced empty stdout"
    return json.loads(out)


def test_stdio_client_suite_test_mcp_server() -> None:
    client_bin, server_bin = _require_bins()
    res = _run_client(
        [
            client_bin,
            "--stdio",
            "--server-bin",
            server_bin,
            "--suite",
            "testMcpServer",
        ],
        timeout_s=90.0,
    )
    assert res.get("ok") is True
    assert res.get("suite") == "testMcpServer"
    assert res.get("transport") == "stdio"
    assert int(res.get("callbackThreads", 0)) >= 2
    assert res.get("samplingEvent") is True
    assert res.get("elicitationEvent") is True
    assert res.get("rootsEvent") is True
    assert res.get("customRequestEvent") is True
    assert res.get("progressEvent") is True
    assert res.get("genericNotificationEvent") is True
    assert res.get("toolsListChangedEvent") is True
    assert res.get("timeoutEvent") is True
    assert res.get("requestFailedEvent") is True
    assert res.get("startedCount") == 2
    assert res.get("stoppedCount") == 2


def test_http_client_suite_test_mcp_server() -> None:
    client_bin, server_bin = _require_bins()
    port = pick_free_port()

    proc = subprocess.Popen(
        [server_bin, "--http", "--port", str(port)],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        text=True,
        env=os.environ.copy(),
    )
    try:
        _wait_listening(port, timeout_s=3.0)
        # Exercise non-root path to ensure URL parsing works.
        url = f"http://127.0.0.1:{port}/mcp"
        res = _run_client(
            [
                client_bin,
                "--http",
                "--url",
                url,
                "--suite",
                "testMcpServer",
            ],
            timeout_s=90.0,
        )
        assert res.get("ok") is True
        assert res.get("suite") == "testMcpServer"
        assert res.get("transport") == "http"
        assert int(res.get("callbackThreads", 0)) >= 2
        assert res.get("samplingEvent") is True
        assert res.get("elicitationEvent") is True
        assert res.get("rootsEvent") is True
        assert res.get("customRequestEvent") is True
        assert res.get("progressEvent") is True
        assert res.get("genericNotificationEvent") is True
        assert res.get("toolsListChangedEvent") is True
        assert res.get("timeoutEvent") is True
        assert res.get("requestFailedEvent") is True
        assert res.get("startedCount") == 2
        assert res.get("stoppedCount") == 2
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=2.0)
            except (subprocess.TimeoutExpired, OSError, ProcessLookupError):
                proc.kill()
