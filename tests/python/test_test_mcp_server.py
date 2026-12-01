#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Unified feature test runner for `testMcpServer`.

Transports covered:
- `stdio` (JSON-RPC on stdin/stdout)
- `http` (POST requests + SSE notifications)
"""

import json
import os
import subprocess
import time

import pytest

from _harness import (
    BaseClient,
    DEFAULT_BIN,
    HttpClient,
    META_CLIENT_CAPABILITIES,
    META_PROTOCOL_VERSION,
    StdioClient,
    TestFailure,
    discover_server,
    pick_free_port,
    poll_task,
    require,
    require_rpc_error,
    start_task,
    tool_call,
)


def _assert_invalid_params_response(resp: dict) -> None:
    require(resp.get("error", {}).get("code") == -32602, f"expected Invalid params response: {resp!r}")


def _assert_header_mismatch_response(resp: dict) -> None:
    require(resp.get("error", {}).get("code") == -32020, f"expected HeaderMismatch response: {resp!r}")


def _assert_missing_capability_response(resp: dict) -> None:
    require(resp.get("error", {}).get("code") == -32021,
            f"expected MissingRequiredClientCapability response: {resp!r}")


def _assert_server_error_response(resp: dict, text: str) -> None:
    err = resp.get("error", {})
    require(err.get("code") == -32000, f"expected JSON-RPC server error response: {resp!r}")
    require(text in str(err.get("message", "")), f"expected error message containing {text!r}: {resp!r}")


def test_requeststate_crypto_selftest() -> None:
    # MRTR requestState protection (HMAC-SHA256 + AES-256-GCM) is a server-owned
    # concern: the server signs/encrypts the continuation state it hands out and
    # verifies it on retry. The server binary runs these transport-free unit
    # checks under `--selftest` and exits 0 on success.
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    proc = subprocess.run(
        [server_bin, "--selftest"],
        capture_output=True,
        text=True,
        timeout=30,
    )
    require(
        proc.returncode == 0,
        f"selftest exited {proc.returncode}: {proc.stdout!r} {proc.stderr!r}",
    )
    require("selftest OK" in proc.stdout, f"unexpected selftest output: {proc.stdout!r}")


def test_stdio_startup_log_is_generic_and_stdout_stays_clean() -> None:
    """The reusable stdio transport must not claim an example identity."""

    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    proc = subprocess.run(
        [server_bin, "--stdio"],
        stdin=subprocess.DEVNULL,
        capture_output=True,
        text=True,
        timeout=10,
    )
    require(
        proc.returncode == 0,
        f"stdio fixture exited {proc.returncode}: {proc.stderr!r}",
    )
    require(
        proc.stdout == "",
        f"stdio startup must not write non-JSON text to stdout: {proc.stdout!r}",
    )
    require(
        "Stdio transport started; reading JSON-RPC messages from stdin"
        in proc.stderr,
        f"generic stdio startup event is missing: {proc.stderr!r}",
    )
    require(
        "bash" not in proc.stderr.lower(),
        f"generic stdio transport leaked the bash example identity: {proc.stderr!r}",
    )


@pytest.mark.parametrize("transport", ["stdio", "http"])
def test_handler_exception_details_are_not_exposed(transport: str) -> None:
    """Application exception text must not reach JSON-RPC responses or logs."""

    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = (
        StdioClient(server_bin)
        if transport == "stdio"
        else HttpClient(server_bin, pick_free_port())
    )
    try:
        discover_server(client)
        response = client.request("test/throw_secret", {})
        error = response.get("error", {})
        require(error.get("code") == -32603, f"expected Internal error: {response!r}")
        require(
            error.get("message") == "Extension handler failed",
            f"wire error should be stable and sanitized: {response!r}",
        )
        require(
            "fixture-secret-must-not-leak" not in str(response),
            f"application exception text leaked to the client: {response!r}",
        )
        stderr_text = "\n".join(client._stderr_tail)
        require(
            "fixture-secret-must-not-leak" not in stderr_text,
            f"application exception text leaked to stderr: {stderr_text!r}",
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", ["stdio", "http"])
def test_custom_handler_explicit_error_and_invalid_data(transport: str) -> None:
    """Typed extension errors preserve valid data and contain malformed data."""

    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = (
        StdioClient(server_bin)
        if transport == "stdio"
        else HttpClient(server_bin, pick_free_port())
    )
    try:
        discover_server(client)
        explicit = client.request("test/explicit_error", {})
        error = explicit.get("error", {})
        require(error.get("code") == -32042, f"custom error code lost: {explicit!r}")
        require(
            error.get("message") == "Fixture extension error",
            f"custom error message lost: {explicit!r}",
        )
        require(
            error.get("data") == {"reason": "expected"},
            f"custom error data lost: {explicit!r}",
        )

        malformed = client.request("test/malformed_error_data", {})
        malformed_error = malformed.get("error", {})
        require(
            malformed_error.get("code") == -32603,
            f"malformed custom error data must become Internal error: {malformed!r}",
        )
        require(
            malformed_error.get("message")
            == "Extension handler returned invalid serialized error data",
            f"malformed custom error data was not contained: {malformed!r}",
        )
        require("data" not in malformed_error, f"invalid data leaked: {malformed!r}")
    finally:
        client.close()


def test_http_header_validation() -> None:
    # SEP-2243: the MCP-Protocol-Version header must match the per-request `_meta`
    # version, the Mcp-Method header must match the body method, and an
    # unsupported version is rejected. Session headers, initialize handshakes,
    # and batch arrays are outside this protocol surface.
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(server_bin, pick_free_port())
    try:
        discover_server(client)

        # Header version contradicting the _meta version -> -32020 HeaderMismatch.
        client._extra_headers["MCP-Protocol-Version"] = "1999-01-01"
        resp = client.request("tools/list", {})
        client._extra_headers.pop("MCP-Protocol-Version", None)
        require(
            resp.get("error", {}).get("code") in (-32020, -32022),
            f"contradicting MCP-Protocol-Version header should be rejected: {resp!r}",
        )

        # Mcp-Method header contradicting the body method -> -32020 HeaderMismatch.
        client._extra_headers["Mcp-Method"] = "tools/call"
        resp = client.request("tools/list", {})
        client._extra_headers.pop("Mcp-Method", None)
        require(
            resp.get("error", {}).get("code") == -32020,
            f"contradicting Mcp-Method header should be rejected: {resp!r}",
        )
    finally:
        client.close()


def test_missing_protocol_version_is_rejected() -> None:
    # Every non-discover request must carry the `_meta` protocol version.
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = StdioClient(server_bin)
    try:
        # Bypass _inject_meta by sending a raw request without `_meta`.
        client._send({"jsonrpc": "2.0", "id": "no-meta", "method": "tools/list", "params": {}})
        resp = client._wait_response("no-meta", timeout_s=5.0)
        require(
            resp.get("error", {}).get("code") == -32602,
            f"request without _meta protocol version should be -32602: {resp!r}",
        )

        # An unsupported protocol version is rejected with -32022.
        client._send(
            {
                "jsonrpc": "2.0",
                "id": "bad-version",
                "method": "tools/list",
                "params": {
                    "_meta": {
                        META_PROTOCOL_VERSION: "1999-01-01",
                        META_CLIENT_CAPABILITIES: {},
                    }
                },
            }
        )
        resp = client._wait_response("bad-version", timeout_s=5.0)
        require(
            resp.get("error", {}).get("code") == -32022,
            f"unsupported protocol version should be -32022: {resp!r}",
        )
    finally:
        client.close()


def test_http_authentication_and_authorization_policies() -> None:
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(server_bin, pick_free_port(), env_extra={"MCP_TEST_AUTH_TOKEN": "secret"})
    try:
        client.configure_client({})
        # Missing token: HTTP status/challenge carry OAuth semantics while the
        # JSON-RPC body preserves request correlation and a useful error.
        status, headers, body = client.raw_request(
            "server/discover", {}, timeout_s=2.0
        )
        require(status == 401, f"missing auth token must be HTTP 401: {status}")
        require(
            headers.get("www-authenticate"),
            f"missing auth token must include WWW-Authenticate: {headers}",
        )
        denied_body = json.loads(body)
        _assert_server_error_response(denied_body, "Missing or invalid token")

        client._extra_headers["Authorization"] = "Bearer secret"
        discover_server(client)
        ok = client.request("tools/list", {})
        require("result" in ok, f"authenticated tools/list should succeed: {ok!r}")
    finally:
        client.close()

    denied = HttpClient(server_bin, pick_free_port(), env_extra={"MCP_TEST_AUTHZ_DENY_METHOD": "tools/list"})
    try:
        discover_server(denied)
        status, _headers, body = denied.raw_request("tools/list", {})
        require(status == 403, f"authorization denial must be HTTP 403: {status}")
        resp = json.loads(body)
        _assert_server_error_response(resp, "Forbidden by test authorization policy")
        allowed = denied.request("prompts/list", {})
        require("result" in allowed, f"allowed method should still work after authz denial: {allowed!r}")
    finally:
        denied.close()


def test_stdio_authorization_callback() -> None:
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = StdioClient(server_bin, env_extra={"MCP_TEST_AUTHZ_DENY_METHOD": "tools/list"})
    try:
        discover_server(client)
        resp = client.request("tools/list", {})
        _assert_server_error_response(resp, "Forbidden by test authorization policy")
        allowed = client.request("prompts/list", {})
        require("result" in allowed, f"allowed stdio method should still work after authz denial: {allowed!r}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", ["stdio", "http"])
def test_jsonrpc_spec_validation_layer_rejects_malformed_wire_messages(transport: str) -> None:
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client: BaseClient
    if transport == "stdio":
        client = StdioClient(server_bin)
    else:
        client = HttpClient(server_bin, pick_free_port())
    try:
        discover_server(client)

        # A malformed message that is request-shaped (has id) must be rejected
        # with -32600 Invalid Request. (method + result is neither a valid
        # request nor response.)
        malformed_request = {
            "jsonrpc": "2.0",
            "id": "malformed-client-request",
            "method": "tools/list",
            "params": [],
            "result": {},
        }
        malformed_notification = {
            "jsonrpc": "2.0",
            "method": "notifications/cancelled",
            "params": [],
        }

        if isinstance(client, HttpClient):
            status, _headers, body = client._http_post(malformed_request, timeout_s=5.0)
            require(
                status == 400,
                f"malformed message should be rejected by HTTP validation: {status}; body={body!r}",
            )
            parsed = json.loads(body) if body.strip() else None
            require(
                isinstance(parsed, dict) and parsed.get("error", {}).get("code") == -32600,
                f"expected Invalid Request error: {parsed!r}",
            )

            # JSON-RPC batch arrays are rejected by the transport.
            status, _headers, body = client._http_post(
                [{"jsonrpc": "2.0", "id": "b1", "method": "tools/list", "params": {}}], timeout_s=5.0
            )
            require(status == 400, f"JSON-RPC batch must be rejected: {status}; body={body!r}")

            # JSON-RPC notifications never receive a JSON-RPC response, even
            # when malformed. HTTP acknowledges receipt with an empty 202.
            status, _headers, body = client._http_post(
                malformed_notification, timeout_s=5.0
            )
            require(
                status == 202 and not body.strip(),
                f"malformed notification must be dropped without a body: "
                f"{status}; body={body!r}",
            )
        else:
            client._send(malformed_request)
            err = client._wait_response("malformed-client-request", timeout_s=5.0)
            require(
                err.get("error", {}).get("code") == -32600,
                f"malformed stdio request should be rejected: {err!r}",
            )
            client._send(malformed_notification)
            with pytest.raises(TestFailure):
                client._wait_response("None", timeout_s=0.3)

            # The malformed notification must not poison subsequent traffic.
            follow_up = client.request("tools/list", {})
            require(
                "result" in follow_up,
                f"server stopped after malformed notification: {follow_up!r}",
            )
    finally:
        client.close()


def _assert_pagination_and_cursors(client: BaseClient) -> None:
    # tools/list
    t0 = client.request("tools/list", {}).get("result", {}).get("tools", [])
    t_limited = client.request("tools/list", {"limit": 1}).get("result", {})
    t_cursor = t_limited.get("nextCursor")
    require(
        isinstance(t_cursor, str) and t_cursor.startswith("mcp-offset:"),
        f"tools/list nextCursor must be opaque: {t_limited!r}",
    )
    t1 = client.request("tools/list", {"cursor": t_cursor}).get("result", {}).get("tools", [])
    require(isinstance(t0, list) and isinstance(t1, list), "tools/list shape invalid")
    require(len(t1) == max(len(t0) - 1, 0), f"tools/list cursor did not offset by one page: {len(t0)} -> {len(t1)}")

    # prompts/list
    p0 = client.request("prompts/list", {}).get("result", {}).get("prompts", [])
    p_limited = client.request("prompts/list", {"limit": 1}).get("result", {})
    p_cursor = p_limited.get("nextCursor")
    require(
        isinstance(p_cursor, str) and p_cursor.startswith("mcp-offset:"),
        f"prompts/list nextCursor must be opaque: {p_limited!r}",
    )
    p1 = client.request("prompts/list", {"cursor": p_cursor}).get("result", {}).get("prompts", [])
    require(isinstance(p0, list) and isinstance(p1, list), "prompts/list shape invalid")
    require(len(p1) == max(len(p0) - 1, 0), f"prompts/list cursor did not offset by one page: {len(p0)} -> {len(p1)}")

    # resources/list
    r0 = client.request("resources/list", {}).get("result", {}).get("resources", [])
    r_limited = client.request("resources/list", {"limit": 1}).get("result", {})
    r_cursor = r_limited.get("nextCursor")
    require(
        isinstance(r_cursor, str) and r_cursor.startswith("mcp-offset:"),
        f"resources/list nextCursor must be opaque: {r_limited!r}",
    )
    r1 = client.request("resources/list", {"cursor": r_cursor}).get("result", {}).get("resources", [])
    require(isinstance(r0, list) and isinstance(r1, list), "resources/list shape invalid")
    require(len(r1) == max(len(r0) - 1, 0), f"resources/list cursor did not offset by one page: {len(r0)} -> {len(r1)}")

    # templates list
    tpl0 = client.request("resources/templates/list", {}).get("result", {}).get("resourceTemplates", [])
    tpl_limited = client.request("resources/templates/list", {"limit": 1}).get("result", {})
    tpl_cursor = tpl_limited.get("nextCursor")
    if len(tpl0) > 1:
        require(
            isinstance(tpl_cursor, str) and tpl_cursor.startswith("mcp-offset:"),
            f"resources/templates/list nextCursor must be opaque: {tpl_limited!r}",
        )
        tpl1 = client.request("resources/templates/list", {"cursor": tpl_cursor}).get("result", {}).get("resourceTemplates", [])
        require(isinstance(tpl1, list), "resources/templates/list shape invalid")
        require(len(tpl1) == max(len(tpl0) - 1, 0), f"resources/templates/list cursor did not offset by one page: {len(tpl0)} -> {len(tpl1)}")
    require(isinstance(tpl0, list), "resources/templates/list shape invalid")

    # Invalid cursor: clients must use opaque server cursors.
    bad = client.request("tools/list", {"cursor": "not-an-int"})
    require_rpc_error(bad, -32602)

    # Out-of-range cursor should yield empty lists.
    oo = client.request("tools/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("tools", [])
    require(isinstance(oo, list) and len(oo) == 0, f"out-of-range cursor should be empty: {oo}")


def _assert_cancellation(client: BaseClient) -> None:
    # Run a long call in the background, then cancel it cooperatively. In the
    # stateless model the tool observes notifications/cancelled and returns early
    # with an isError CallToolResult (there is no per-session suppression).
    import threading

    done: dict[str, object] = {}

    def _run() -> None:
        try:
            done["resp"] = client.request_with_id(
                "cancel_stdio_http",
                "tools/call",
                {"name": "test_cancellable_sleep", "arguments": {"totalMs": 3000, "tickMs": 25, "emitProgress": False}},
                timeout_s=5.0,
            )
        except Exception as e:
            done["error"] = e

    th = threading.Thread(target=_run, daemon=True)
    th.start()
    time.sleep(0.2)
    client.notify("notifications/cancelled", {"requestId": "cancel_stdio_http"})
    th.join(timeout=5.0)
    require(not th.is_alive(), "cancellable request wait did not finish after cancellation")
    resp = done.get("resp")
    require(isinstance(resp, dict), f"cancelled request should still complete: {done!r}")
    result = resp.get("result", {})
    sc = result.get("structuredContent", {})
    require(
        result.get("isError") is True and sc.get("cancelled") is True,
        f"cancelled tool call should return an isError/cancelled result: {resp!r}",
    )
    require(
        sc.get("elapsedMs", 3000) < 3000,
        f"cancellation should stop the tool early: {resp!r}",
    )


@pytest.mark.parametrize("transport", ["stdio", "http"])
def test_test_mcp_server_features(transport: str) -> None:
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN

    if transport == "stdio":
        client: BaseClient = StdioClient(server_bin)
    else:
        client = HttpClient(server_bin, pick_free_port())

    try:
        # Stateless discovery (no handshake, no roots/list, no batching, no ping).
        discover_server(client)

        # Strict built-in params validation should report -32602 before domain lookup/execution.
        # HTTP object-addressed methods first require SEP-2243 `Mcp-Name` routing
        # headers, which cannot be derived when the body omits the name/URI.
        if transport == "http":
            _assert_header_mismatch_response(client.request("tools/call", {"arguments": {}}))
        else:
            _assert_invalid_params_response(client.request("tools/call", {"arguments": {}}))
        _assert_invalid_params_response(client.request("tools/call", {"name": "test_echo", "arguments": []}))
        if transport == "http":
            _assert_header_mismatch_response(client.request("resources/read", {}))
            _assert_header_mismatch_response(client.request("prompts/get", {}))
        else:
            _assert_invalid_params_response(client.request("resources/read", {}))
            _assert_invalid_params_response(client.request("prompts/get", {}))
        # On HTTP, the required Mcp-Name routing header is validated before
        # method/capability admission. Stdio has no routing headers and reaches
        # the tasks capability gate first.
        if transport == "http":
            _assert_header_mismatch_response(client.request("tasks/get", {}))
        else:
            _assert_missing_capability_response(client.request("tasks/get", {}))

        # custom methods. test/emit_notification emits on the request's response
        # stream, so pass a progressToken to open an SSE response on HTTP.
        r = client.request("test/echo", {"x": 1})
        require(r.get("result", {}).get("ok") is True, f"test/echo failed: {r}")
        require(r.get("result", {}).get("params", {}).get("x") == 1, f"test/echo params mismatch: {r}")
        client.events.clear_notifications()
        r2 = client.request("test/emit_notification", {"tag": "t1", "_meta": {"progressToken": "tok_emit"}})
        require(r2.get("result", {}).get("ok") is True, f"test/emit_notification failed: {r2}")
        client.wait_notification("notifications/test", timeout_s=5.0, predicate=lambda n: n.get("params", {}).get("tag") == "t1")

        # tools/list
        tl = client.request("tools/list", {})
        tools = tl.get("result", {}).get("tools", [])
        names = {t.get("name") for t in tools}
        for expected in {
            "test_echo",
            "test_progress",
            "test_tool_send_notification",
            "test_cancellable_sleep",
            "test_notify_resource_updated",
            "test_tool_metadata",
            "test_registry_mutate",
        }:
            require(expected in names, f"tools/list missing {expected}; got={sorted(names)}")

        # Tool data types coverage: verify optional metadata fields are surfaced.
        meta_tools = [t for t in tools if t.get("name") == "test_tool_metadata"]
        require(len(meta_tools) == 1, f"expected exactly one test_tool_metadata entry; got={meta_tools}")
        mt = meta_tools[0]
        require(isinstance(mt.get("title"), str) and mt.get("title"), f"missing title in tool metadata: {mt}")
        require(isinstance(mt.get("icons"), list) and mt.get("icons"), f"missing icons[] in tool metadata: {mt}")
        require(isinstance(mt.get("outputSchema"), dict), f"missing outputSchema in tool metadata: {mt}")
        annotations = mt.get("annotations", {})
        require(isinstance(annotations, dict), f"missing annotations in tool metadata: {mt}")
        require(annotations.get("title") == "Test Tool Metadata", f"annotations.title missing: {mt}")
        require(annotations.get("readOnlyHint") is True, f"annotations.readOnlyHint missing: {mt}")
        require(annotations.get("destructiveHint") is False, f"annotations.destructiveHint missing: {mt}")
        require(annotations.get("idempotentHint") is True, f"annotations.idempotentHint missing: {mt}")
        require(annotations.get("openWorldHint") is False, f"annotations.openWorldHint missing: {mt}")
        require("purpose" not in annotations, f"generic annotations must not be emitted for tools: {mt}")
        require(
            isinstance(mt.get("execution"), dict) and mt.get("execution", {}).get("taskSupport") == "optional",
            f"missing execution.taskSupport in tool metadata: {mt}",
        )
        sleep_tools = [t for t in tools if t.get("name") == "test_cancellable_sleep"]
        require(
            sleep_tools and sleep_tools[0].get("execution", {}).get("taskSupport") == "optional",
            f"test_cancellable_sleep should support tasks: {sleep_tools}",
        )

        # Invalid root schemas must be rejected at registration. Full JSON
        # Schema 2020-12 keywords (e.g. dependentRequired) are supported and
        # MUST register successfully.
        invalid_schema = tool_call(client, "test_registry_mutate", {"kind": "invalid_tool_schema", "op": "add", "id": "root"})
        invalid_name = invalid_schema.get("structuredContent", {}).get("name")
        supported_schema = tool_call(client, "test_registry_mutate", {"kind": "advanced_schema_tool", "op": "add", "id": "dep"})
        supported_name = supported_schema.get("structuredContent", {}).get("name")
        after_invalid_tools = client.request("tools/list", {}).get("result", {}).get("tools", [])
        after_invalid_names = {t.get("name") for t in after_invalid_tools}
        require(invalid_name not in after_invalid_names, f"invalid root tool schema was registered: {after_invalid_names}")
        require(supported_name in after_invalid_names, f"JSON Schema 2020-12 keyword tool should register: {after_invalid_names}")

        # SEP-2663 tasks: declaring the tasks extension makes the server run
        # task-capable tools (taskSupport optional) as tasks (resultType:"task").
        tasks_caps = {"roots": {}, "extensions": {"io.modelcontextprotocol/tasks": {}}}
        client.configure_client(tasks_caps)

        # A task-augmented tools/call returns a CreateTaskResult immediately; the
        # outcome is fetched by polling tasks/get (which does not block).
        task_start = time.time()
        task_id = start_task(client, "test_cancellable_sleep", {"totalMs": 250, "tickMs": 25, "emitProgress": False})
        require(time.time() - task_start < 1.5, "task-augmented tools/call should return promptly")
        task_done = poll_task(client, task_id, timeout_s=5.0)
        require(task_done.get("status") == "completed", f"tasks/get should report completed: {task_done}")
        require(
            task_done.get("result", {}).get("structuredContent", {}).get("ok") is True,
            f"tasks/get did not return tool result: {task_done}",
        )

        # task cancellation uses tasks/cancel and transitions to cancelled.
        cancel_task_id = start_task(client, "test_cancellable_sleep", {"totalMs": 3000, "tickMs": 25, "emitProgress": False})
        cancelled_ack = client.request("tasks/cancel", {"taskId": cancel_task_id}, timeout_s=5.0)
        require("result" in cancelled_ack, f"tasks/cancel should ack: {cancelled_ack}")
        cancel_state = poll_task(client, cancel_task_id, timeout_s=5.0)
        require(cancel_state.get("status") == "cancelled", f"task should be cancelled: {cancel_state}")

        # SEP-2663: a tool-level isError CallToolResult is a COMPLETED task (the
        # `failed` status is reserved for protocol/JSON-RPC errors). tasks/get
        # returns the CallToolResult (with isError:true) in `result`.
        errored_task_id = start_task(client, "test_notify_resource_updated", {})
        errored_state = poll_task(client, errored_task_id, timeout_s=5.0)
        require(errored_state.get("status") == "completed",
                f"isError tool result should complete the task: {errored_state}")
        require(errored_state.get("result", {}).get("isError") is True,
                f"completed task should preserve the isError CallToolResult: {errored_state}")
        require("error" not in errored_state,
                f"a completed (isError) task must not carry a JSON-RPC error field: {errored_state}")

        # Without the tasks extension the same tool runs inline (resultType:"complete").
        client.configure_client({"roots": {}})
        inline = tool_call(client, "test_cancellable_sleep", {"totalMs": 50, "tickMs": 25, "emitProgress": False})
        require(inline.get("resultType", "complete") == "complete", f"non-tasks client should run inline: {inline}")

        # tools/call echo returns structuredContent
        tr = tool_call(client, "test_echo", {"a": 1})
        require(isinstance(tr.get("structuredContent"), dict), f"test_echo missing structuredContent: {tr}")
        require(tr["structuredContent"].get("arguments", {}).get("a") == 1, f"test_echo mismatch: {tr}")

        # custom notification from a Tool subclass via protected helper. The
        # helper emits on the request's response stream, so a progressToken opens
        # an SSE response on HTTP that carries the notification.
        client.events.clear_notifications()
        tn = tool_call(client, "test_tool_send_notification", {"tag": "tool-helper"}, progress_token="tok_tool_notif")
        require(tn.get("structuredContent", {}).get("sent") is True, f"tool notification helper did not report sent: {tn}")
        client.wait_notification(
            "notifications/test/tool",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("surface") == "tool"
            and n.get("params", {}).get("tag") == "tool-helper",
        )

        # progress notifications from tools
        client.events.clear_notifications()
        token = "tok_tool_progress"
        tool_call(client, "test_progress", {"steps": 3, "delayMs": 10}, progress_token=token)
        client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == token,
        )

        # resources/list + read
        rl = client.request("resources/list", {})
        resources = rl.get("result", {}).get("resources", [])
        uris = {r.get("uri") for r in resources}
        for expected in {
            "test://static/text",
            "test://notify/resource",
            "test://static/json",
            "test://static/blob",
            "test://dynamic/a",
            "test://dynamic/b",
        }:
            require(expected in uris, f"resources/list missing {expected}; got={sorted(uris)}")
        static_text = next((r for r in resources if r.get("uri") == "test://static/text"), {})
        require(static_text.get("title") == "Static Test Resource", f"resource metadata title missing: {static_text}")
        require(
            isinstance(static_text.get("icons"), list) and static_text.get("icons"),
            f"resource metadata icons missing: {static_text}",
        )
        resource_annotations = static_text.get("annotations", {})
        require(isinstance(resource_annotations, dict), f"resource metadata annotations missing: {static_text}")
        require(resource_annotations.get("audience") == ["assistant"], f"resource annotation audience missing: {static_text}")
        require(resource_annotations.get("priority") == 0.8, f"resource annotation priority missing: {static_text}")
        require(
            resource_annotations.get("lastModified") == "2026-07-28T00:00:00Z",
            f"resource annotation lastModified missing: {static_text}",
        )
        require(static_text.get("_meta", {}).get("testMetadata") is True, f"resource _meta missing: {static_text}")

        rr = client.request("resources/read", {"uri": "test://static/blob"})
        contents = rr.get("result", {}).get("contents", [])
        require(isinstance(contents, list) and contents, f"resources/read missing contents: {rr}")
        require(contents[0].get("blob") == "aGVsbG8=", f"blob mismatch: {contents[0]}")
        require("text" not in contents[0], f"resources/read content item must not contain both text and blob: {contents[0]}")

        # custom notification from a Resource subclass via protected helper
        # (delivered inline; progressToken opens the SSE response on HTTP).
        client.events.clear_notifications()
        rr_notify = client.request("resources/read", {"uri": "test://notify/resource", "_meta": {"progressToken": "tok_res_notif"}})
        require("result" in rr_notify, f"notify resources/read missing result: {rr_notify}")
        client.wait_notification(
            "notifications/test/resource",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("surface") == "resource"
            and n.get("params", {}).get("uri") == "test://notify/resource",
        )

        # resources/templates/list
        rtl = client.request("resources/templates/list", {})
        templates = rtl.get("result", {}).get("resourceTemplates", [])
        tpls = {t.get("uriTemplate") for t in templates}
        require("test://templated/{name}" in tpls, f"missing templated resource template: {templates}")
        templated = next((t for t in templates if t.get("uriTemplate") == "test://templated/{name}"), {})
        require(templated.get("title") == "Templated Test Resource", f"template metadata title missing: {templated}")
        require(
            isinstance(templated.get("icons"), list) and templated.get("icons"),
            f"template metadata icons missing: {templated}",
        )
        template_annotations = templated.get("annotations", {})
        require(isinstance(template_annotations, dict), f"template metadata annotations missing: {templated}")
        require(template_annotations.get("audience") == ["user"], f"template annotation audience missing: {templated}")
        require(template_annotations.get("priority") == 0.5, f"template annotation priority missing: {templated}")
        require(
            template_annotations.get("lastModified") == "2026-07-28T00:00:00Z",
            f"template annotation lastModified missing: {templated}",
        )
        require(templated.get("_meta", {}).get("templateMetadata") is True, f"template _meta missing: {templated}")

        # read templated resource
        rr2 = client.request("resources/read", {"uri": "test://templated/foo"})
        c2 = rr2.get("result", {}).get("contents", [])
        require(isinstance(c2, list) and c2, f"templated resources/read missing contents: {rr2}")
        require("text" in c2[0] and "templated:foo" in c2[0]["text"], f"templated read mismatch: {c2[0]}")

        # prompts/list preserves latest optional metadata fields.
        pl = client.request("prompts/list", {})
        prompts = pl.get("result", {}).get("prompts", [])
        hello_prompt = next((p for p in prompts if p.get("name") == "test_hello"), {})
        require(hello_prompt.get("title") == "Hello Prompt", f"prompt metadata title missing: {hello_prompt}")
        require(
            isinstance(hello_prompt.get("icons"), list) and hello_prompt.get("icons"),
            f"prompt metadata icons missing: {hello_prompt}",
        )
        require(
            "annotations" not in hello_prompt,
            f"prompt annotations are intentionally omitted by this fixture: {hello_prompt}",
        )
        require(hello_prompt.get("_meta", {}).get("promptMetadata") is True, f"prompt _meta missing: {hello_prompt}")

        # progress notifications from resources/read
        client.events.clear_notifications()
        token2 = "tok_res_progress"
        client.request("resources/read", {"uri": "test://static/text", "_meta": {"progressToken": token2}})
        client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == token2,
        )

        # progress notifications from prompts/get
        client.events.clear_notifications()
        token3 = "tok_prompt_progress"
        pr = client.request("prompts/get", {"name": "test_prompt_progress", "arguments": {}, "_meta": {"progressToken": token3}})
        require("result" in pr, f"prompts/get missing result: {pr}")
        client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == token3
            and n.get("params", {}).get("message") == "prompt",
        )

        # custom notification from a Prompt subclass via protected helper
        # (delivered inline; progressToken opens the SSE response on HTTP).
        client.events.clear_notifications()
        pn = client.request(
            "prompts/get",
            {"name": "test_prompt_send_notification", "arguments": {"tag": "prompt-helper"}, "_meta": {"progressToken": "tok_prompt_notif"}},
        )
        require(
            pn.get("result", {}).get("_meta", {}).get("notificationSent") is True,
            f"prompt notification helper did not report sent: {pn}",
        )
        client.wait_notification(
            "notifications/test/prompt",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("surface") == "prompt"
            and n.get("params", {}).get("tag") == "prompt-helper",
        )

        # Subscriptions + resources/updated + list_changed are delivered on a
        # `subscriptions/listen` stream. This requires a background SSE stream,
        # which the HTTP harness supports; stdio has a single blocking stream, so
        # these are exercised over HTTP only.
        if transport == "http":
            assert isinstance(client, HttpClient)

            # resources/updated for a subscribed URI.
            client.events.clear_notifications()
            client.open_listen_stream({"resourceSubscriptions": ["test://static/text"]})
            client.wait_notification(
                "notifications/subscriptions/acknowledged", timeout_s=5.0
            )
            tool_call(client, "test_notify_resource_updated", {"uri": "test://static/text"})
            client.wait_notification(
                "notifications/resources/updated",
                timeout_s=5.0,
                predicate=lambda n: n.get("params", {}).get("uri") == "test://static/text",
            )

            # list_changed notifications via registry mutation.
            client.events.clear_notifications()
            client.open_listen_stream(
                {"toolsListChanged": True, "promptsListChanged": True, "resourcesListChanged": True}
            )
            client.wait_notification(
                "notifications/subscriptions/acknowledged", timeout_s=5.0
            )

            tool_call(client, "test_registry_mutate", {"kind": "tool", "op": "add", "id": "1"})
            client.wait_notification("notifications/tools/list_changed", timeout_s=5.0)
            tool_call(client, "test_registry_mutate", {"kind": "tool", "op": "remove", "id": "1"})

            tool_call(client, "test_registry_mutate", {"kind": "resource", "op": "add", "id": "1"})
            client.wait_notification("notifications/resources/list_changed", timeout_s=5.0)
            tool_call(client, "test_registry_mutate", {"kind": "resource", "op": "remove", "id": "1"})

            tool_call(client, "test_registry_mutate", {"kind": "prompt", "op": "add", "id": "1"})
            client.wait_notification("notifications/prompts/list_changed", timeout_s=5.0)
            tool_call(client, "test_registry_mutate", {"kind": "prompt", "op": "remove", "id": "1"})

        # Cursor-based pagination and cursor edge cases
        _assert_pagination_and_cursors(client)

        # cancellation (both transports)
        _assert_cancellation(client)

    finally:
        client.close()
