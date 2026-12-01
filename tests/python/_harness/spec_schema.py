# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Canonical MCP JSON Schema validation helpers."""

from __future__ import annotations

import json
import os
import subprocess
import threading
from pathlib import Path

from .assertions import TestFailure
from .artifacts import native_binary


def default_spec_root() -> Path:
    """Return the configured or conventional local MCP specification checkout."""
    configured = os.environ.get("MCP_SPEC_ROOT")
    return Path(configured).expanduser() if configured else Path("~/develop/modelcontextprotocol").expanduser()


def default_schema_validator_bin() -> Path:
    """Return the configured or packaged schema-validator executable."""
    configured = os.environ.get("MCP_SCHEMA_VALIDATOR_BIN")
    if configured:
        return Path(configured).expanduser()
    return native_binary("mcp_schema_validator")


class McpSpecSchemaValidator:
    """Persistent adapter around the C++ Draft 2020-12 schema validator."""

    def __init__(self, executable: Path, schema_path: Path) -> None:
        self._lock = threading.Lock()
        self._process = subprocess.Popen(
            [str(executable), "--schema", str(schema_path)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        if self._process.stdin is None or self._process.stdout is None:
            raise TestFailure("failed to open schema-validator pipes")

    def close(self) -> None:
        """Close the validator process and collect it."""
        process = self._process
        if process.poll() is None and process.stdin is not None:
            try:
                process.stdin.close()
            except OSError:
                pass
        try:
            process.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=3.0)

    def check(self, type_name: str, instance: object) -> list[dict]:
        """Return canonical schema errors for `instance` under `$defs[type_name]`."""
        request = json.dumps(
            {"type": type_name, "instance": instance},
            separators=(",", ":"),
        )
        with self._lock:
            if self._process.poll() is not None:
                raise TestFailure(self._startup_failure())
            assert self._process.stdin is not None
            assert self._process.stdout is not None
            self._process.stdin.write(request + "\n")
            self._process.stdin.flush()
            response_line = self._process.stdout.readline()
        if not response_line:
            raise TestFailure(self._startup_failure())
        response = json.loads(response_line)
        return list(response.get("errors", []))

    def assert_valid(self, type_name: str, instance: object) -> None:
        """Raise a useful test failure when an instance violates the spec schema."""
        errors = self.check(type_name, instance)
        if not errors:
            return
        formatted = "; ".join(
            f"{error.get('instanceLocation') or '$'}: {error.get('message')}"
            for error in errors
        )
        raise TestFailure(
            f"{type_name} violates MCP 2026-07-28 schema: {formatted}; "
            f"instance={instance!r}"
        )

    def _startup_failure(self) -> str:
        stderr = ""
        if self._process.stderr is not None:
            stderr = self._process.stderr.read().strip()
        return f"schema validator exited unexpectedly: {stderr}"
