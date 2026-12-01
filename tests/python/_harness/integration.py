# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Shared integration helpers for the focused MCP 2026-07-28 test suites.

Stateless protocol notes for MCP 2026-07-28:
- Capability discovery is `server/discover`; per-request identity rides in `_meta`.
- Notifications arrive on the request's own SSE response stream (use a
  `progressToken`) or on a long-lived `subscriptions/listen` stream.
- Tasks (SEP-2663): the server runs a task-capable tool as a task only when the
  client declares the `io.modelcontextprotocol/tasks` extension; the result is a
  CreateTaskResult (`resultType:"task"`). Poll `tasks/get`; resume an
  `input_required` task with `tasks/update`; cancel with `tasks/cancel`.
- HTTP routing headers (SEP-2243): `MCP-Protocol-Version`, `Mcp-Method`, `Mcp-Name`.

This module deliberately has no pytest tests. Focused test modules import the
specific helpers and constants they need instead of relying on wildcard imports.
"""

import http.client
import base64
import hashlib
import hmac
import json
import os
import time

from .assertions import require
from .clients import BaseClient, HttpClient, StdioClient
from .constants import (
    DEFAULT_BIN,
    META_CLIENT_CAPABILITIES,
    META_CLIENT_INFO,
    META_LOG_LEVEL,
    META_PROTOCOL_VERSION,
    PROTOCOL_VERSION,
)
from .discovery import discover_server
from .tasks import poll_task
from .utils import pick_free_port, routing_header_value

# JSON-RPC / MCP error codes used throughout the spec.
PARSE_ERROR = -32700
INVALID_REQUEST = -32600
METHOD_NOT_FOUND = -32601
INVALID_PARAMS = -32602
INTERNAL_ERROR = -32603
HEADER_MISMATCH = -32020
MISSING_CAPABILITY = -32021
UNSUPPORTED_VERSION = -32022

TASKS_EXTENSION = "io.modelcontextprotocol/tasks"
OAUTH_HS256_SECRET = "0123456789abcdef0123456789abcdef"

TRANSPORTS = ["stdio", "http"]


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------


def _make_client(transport: str, env_extra: dict[str, str] | None = None) -> BaseClient:
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    if transport == "stdio":
        return StdioClient(server_bin, env_extra=env_extra)
    return HttpClient(server_bin, pick_free_port(), env_extra=env_extra)


def _make_discovered(transport: str, env_extra: dict[str, str] | None = None,
                     extra_capabilities: dict | None = None) -> BaseClient:
    client = _make_client(transport, env_extra=env_extra)
    discover_server(client, extra_capabilities=extra_capabilities)
    return client


def _enable_tasks(client: BaseClient, extra_capabilities: dict | None = None) -> None:
    """Declare the tasks extension on the per-request `_meta` client identity."""
    caps: dict = {"roots": {}, "extensions": {TASKS_EXTENSION: {}}}
    if extra_capabilities:
        caps.update(extra_capabilities)
    client.configure_client(caps)


def _result(resp: dict) -> dict:
    require("result" in resp, f"expected result, got: {resp}")
    return resp["result"]


def _error(resp: dict) -> dict:
    require("error" in resp, f"expected error, got: {resp}")
    return resp["error"]


def _require_rate_limit_error(resp: dict) -> dict:
    err = _error(resp)
    require(err.get("code") == -32000, f"expected rate-limit server error: {resp}")
    message = str(err.get("message", "")).lower()
    require("rate" in message and "limit" in message, f"rate limit message missing: {resp}")
    require(isinstance(err.get("data", {}).get("retryAfterMs"), (int, float)), f"retryAfterMs missing: {resp}")
    return err


def _require_error_code(resp: dict, code: int) -> None:
    err = _error(resp)
    require(err.get("code") == code, f"expected JSON-RPC error {code}, got: {resp}")


def _tool_call(client: BaseClient, name: str, arguments: dict, timeout_s: float = 8.0) -> dict:
    resp = client.request("tools/call", {"name": name, "arguments": arguments}, timeout_s=timeout_s)
    return _result(resp)


def _raw_tools_list_with_meta(client: BaseClient, request_id: str, meta: object) -> dict:
    client._send({
        "jsonrpc": "2.0",
        "id": request_id,
        "method": "tools/list",
        "params": {"_meta": meta},
    })
    return client._wait_response(request_id, timeout_s=5.0)


def _require_no_notification(client: BaseClient, method: str, timeout_s: float = 0.4) -> None:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if any(n.get("method") == method for n in client.events.snapshot_notifications()):
            raise AssertionError(f"unexpected notification {method}: {client.events.snapshot_notifications()}")
        time.sleep(0.05)


def _start_task(client: BaseClient, name: str, arguments: dict, timeout_s: float = 8.0) -> str:
    """Start a task-augmented tool call (requires the tasks extension) and return its taskId."""
    resp = client.request("tools/call", {"name": name, "arguments": arguments}, timeout_s=timeout_s)
    result = _result(resp)
    require(result.get("resultType") == "task", f"expected CreateTaskResult (resultType:task): {resp}")
    task_id = result.get("taskId")
    require(isinstance(task_id, str) and task_id, f"CreateTaskResult missing taskId: {resp}")
    return task_id


def _b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).decode("ascii").rstrip("=")


def _oauth_token(
    *,
    sub: str = "user-a",
    scopes: str = "mcp.read mcp.write",
    aud: str,
    iss: str = "https://auth.example.invalid",
    secret: str = OAUTH_HS256_SECRET,
    exp_delta: int = 3600,
) -> str:
    header = {"alg": "HS256", "typ": "JWT", "kid": "test-key"}
    now = int(time.time())
    payload = {
        "iss": iss,
        "sub": sub,
        "aud": aud,
        "iat": now,
        "nbf": now - 5,
        "exp": now + exp_delta,
        "scope": scopes,
    }
    signing_input = ".".join(
        [
            _b64url(json.dumps(header, separators=(",", ":")).encode("utf-8")),
            _b64url(json.dumps(payload, separators=(",", ":")).encode("utf-8")),
        ]
    )
    sig = hmac.new(secret.encode("utf-8"), signing_input.encode("ascii"), hashlib.sha256).digest()
    return f"{signing_input}.{_b64url(sig)}"


def _oauth_env(port: int) -> dict[str, str]:
    return {
        "MCP_TEST_ENABLE_OAUTH": "1",
        "MCP_TEST_OAUTH_HS256_SECRET": OAUTH_HS256_SECRET,
        "MCP_TEST_OAUTH_REQUIRED_SCOPES": "mcp.read",
    }


def _oauth_headers(port: int, *, sub: str = "user-a", scopes: str = "mcp.read mcp.write", aud: str | None = None) -> dict[str, str]:
    resource = aud or f"http://127.0.0.1:{port}/mcp"
    return {"Authorization": "Bearer " + _oauth_token(sub=sub, scopes=scopes, aud=resource)}


def _post(client: HttpClient, method: str, params: dict, req_id, *, timeout_s: float = 5.0):
    """POST a single JSON-RPC request with per-request `_meta` injected.

    Returns (status, headers, parsed_body_or_None). Used by OAuth tests that need
    the raw HTTP status/headers rather than the JSON-RPC body.
    """
    payload = {
        "jsonrpc": "2.0",
        "id": req_id,
        "method": method,
        "params": client._inject_meta(method, params),
    }
    status, headers, body = client._http_post(payload, timeout_s=timeout_s)
    parsed = json.loads(body) if body.strip() else None
    return status, headers, parsed


def _http_post_raw(port: int, payload: object, headers: dict[str, str], timeout_s: float = 5.0):
    body = json.dumps(payload).encode("utf-8")
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout_s)
    try:
        conn.request("POST", "/", body=body, headers=headers)
        resp = conn.getresponse()
        resp_headers = {k.lower(): v for (k, v) in resp.getheaders()}
        resp_body = resp.read().decode("utf-8", errors="replace")
        parsed = json.loads(resp_body) if resp_body.strip() else None
        return resp.status, resp_headers, parsed
    finally:
        conn.close()
