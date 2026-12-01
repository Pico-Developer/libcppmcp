# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Shared test harness for MCP server/client integration tests.

Provides MCP client classes (stdio + HTTP), assertion helpers, discovery
utilities, and task helpers used across test modules.
"""

from .assertions import TestFailure, require, require_rpc_error
from .artifacts import native_binary, native_release_prefix
from .clients import BaseClient, StdioClient, HttpClient
from .constants import (
    PROTOCOL_VERSION,
    META_PROTOCOL_VERSION,
    META_CLIENT_INFO,
    META_CLIENT_CAPABILITIES,
    META_LOG_LEVEL,
    DEFAULT_BIN,
)
from .discovery import discover_server
from .spec_schema import (
    McpSpecSchemaValidator,
    default_schema_validator_bin,
    default_spec_root,
)
from .tasks import poll_task, start_task, tool_call
from .utils import now, pick_free_port, wait_until, routing_header_value

__all__ = [
    "TestFailure",
    "require",
    "require_rpc_error",
    "native_binary",
    "native_release_prefix",
    "BaseClient",
    "StdioClient",
    "HttpClient",
    "PROTOCOL_VERSION",
    "META_PROTOCOL_VERSION",
    "META_CLIENT_INFO",
    "META_CLIENT_CAPABILITIES",
    "META_LOG_LEVEL",
    "DEFAULT_BIN",
    "discover_server",
    "McpSpecSchemaValidator",
    "default_schema_validator_bin",
    "default_spec_root",
    "poll_task",
    "start_task",
    "tool_call",
    "now",
    "pick_free_port",
    "wait_until",
    "routing_header_value",
]
