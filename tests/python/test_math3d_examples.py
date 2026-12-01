#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""End-to-end tests for the 3D math MCP server and client examples."""

from __future__ import annotations

import json
import os
from pathlib import Path
import socket
import subprocess
import time

import pytest

from _harness import native_binary, native_release_prefix, pick_free_port


ROOT = Path(__file__).resolve().parents[2]
SOURCE_PORTRAIT = (
    ROOT / "examples" / "math3d" / "server" / "mcpfolder" / "praveen.jpeg"
)


def _wait_listening(port: int, timeout_s: float = 5.0) -> None:
    deadline = time.monotonic() + timeout_s
    last_error: OSError | None = None
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.5):
                return
        except OSError as error:
            last_error = error
            time.sleep(0.05)
    raise AssertionError(
        f"math3d_server did not listen on 127.0.0.1:{port}: {last_error}"
    )


def _required_artifacts() -> tuple[Path, Path, Path]:
    client = Path(
        os.environ.get("MCP_MATH3D_CLIENT_BIN", str(native_binary("math3d_client")))
    )
    server = Path(
        os.environ.get("MCP_MATH3D_SERVER_BIN", str(native_binary("math3d_server")))
    )
    portrait = Path(
        os.environ.get(
            "MCP_MATH3D_PORTRAIT",
            str(native_release_prefix() / "bin" / "mcpfolder" / "praveen.jpeg"),
        )
    )
    missing = [path for path in (client, server, portrait) if not path.is_file()]
    if missing:
        pytest.skip(
            "3D math example artifacts are missing; run ./build.sh first: "
            + ", ".join(str(path) for path in missing)
        )
    assert portrait.read_bytes() == SOURCE_PORTRAIT.read_bytes()
    return client, server, portrait


def _run_client(arguments: list[str]) -> dict:
    process = subprocess.run(
        arguments,
        check=False,
        capture_output=True,
        text=True,
        timeout=45.0,
    )
    assert process.returncode == 0, (
        f"math3d_client failed with exit {process.returncode}\n"
        f"stderr:\n{process.stderr}\nstdout:\n{process.stdout}"
    )
    summary = json.loads(process.stdout)
    assert summary == {
        "addNumbers": True,
        "largeMatrixDimension": 32,
        "multiply4x4": True,
        "multiplyNumbers": True,
        "portraitBytes": len(SOURCE_PORTRAIT.read_bytes()),
        "resourceRead": True,
        "server": "math3d-server",
        "success": True,
        "taskCompleted": True,
        "taskCreated": True,
        "transformVector": True,
    }
    return summary


def test_math3d_examples_over_stdio() -> None:
    """The sample client verifies tools, tasks, and resource over stdio."""

    client, server, _portrait = _required_artifacts()
    _run_client([str(client), "--stdio", str(server), "--stdio"])


def test_math3d_examples_over_http() -> None:
    """The sample client verifies tools, tasks, and resource over HTTP."""

    client, server, _portrait = _required_artifacts()
    port = pick_free_port()
    process = subprocess.Popen(
        [str(server), "--http", "--port", str(port)],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        _wait_listening(port)
        _run_client(
            [str(client), "--http", f"http://127.0.0.1:{port}/mcp"]
        )
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=2.0)
