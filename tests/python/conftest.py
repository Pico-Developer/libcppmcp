# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Shared pytest fixtures for MCP integration tests.

Provides parametrized client fixtures over stdio + HTTP transports with
guaranteed teardown, so individual tests no longer need hand-rolled
try/finally blocks for client lifecycle management.
"""

from __future__ import annotations

import os

import pytest

from _harness import (
    BaseClient,
    DEFAULT_BIN,
    HttpClient,
    McpSpecSchemaValidator,
    StdioClient,
    default_schema_validator_bin,
    default_spec_root,
    discover_server,
    pick_free_port,
)


def _resolve_server_bin() -> str:
    """Resolve the test server binary path from env or default location."""
    return os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN


@pytest.fixture(scope="session")
def server_bin() -> str:
    """Session-scoped path to the testMcpServer binary."""
    return _resolve_server_bin()


@pytest.fixture(scope="session")
def spec_schema_validator() -> McpSpecSchemaValidator:
    """Validate test traffic against the local canonical 2026-07-28 schema."""
    schema_path = (
        default_spec_root() / "schema" / "2026-07-28" / "schema.json"
    )
    executable = default_schema_validator_bin()
    if not schema_path.is_file():
        pytest.fail(
            f"MCP 2026-07-28 schema not found: {schema_path}; "
            "set MCP_SPEC_ROOT to the local modelcontextprotocol checkout"
        )
    if not executable.is_file():
        pytest.fail(
            f"MCP schema validator binary not found: {executable}; run ./build.sh "
            "or set MCP_SCHEMA_VALIDATOR_BIN"
        )
    validator = McpSpecSchemaValidator(executable, schema_path)
    yield validator
    validator.close()


@pytest.fixture(params=["stdio", "http"])
def client(request: pytest.FixtureRequest, server_bin: str) -> BaseClient:
    """Parametrized MCP client (stdio + HTTP) with guaranteed teardown.

    Tests using this fixture automatically run twice — once per transport.
    The client is freshly constructed per test and closed in teardown.
    """
    transport = request.param
    if transport == "stdio":
        c: BaseClient = StdioClient(server_bin)
    else:
        c = HttpClient(server_bin, pick_free_port())
    yield c
    c.close()


@pytest.fixture(params=["stdio", "http"])
def discovered_client(request: pytest.FixtureRequest, server_bin: str) -> BaseClient:
    """Like `client`, but also runs `server/discover` before yielding.

    The client is configured with default `roots` capability and a
    successful `server/discover` response is asserted.
    """
    transport = request.param
    if transport == "stdio":
        c: BaseClient = StdioClient(server_bin)
    else:
        c = HttpClient(server_bin, pick_free_port())
    try:
        discover_server(c)
        yield c
    finally:
        c.close()
