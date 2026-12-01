# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""MCP 2026-07-28 coverage for limits, rich metadata, and rate limiting.

Exercises JSON Schema 2020-12 validation, payload/resource size caps, rich
serverInfo/tool/prompt metadata, experimental + typed client capabilities, and
token-bucket rate limiting by principal.
"""

import http.client
import json
import os

import pytest

from _harness import (
    DEFAULT_BIN,
    HttpClient,
    META_CLIENT_CAPABILITIES,
    META_CLIENT_INFO,
    META_PROTOCOL_VERSION,
    PROTOCOL_VERSION,
    discover_server,
    pick_free_port,
    require,
)
from _harness.integration import (
    HEADER_MISMATCH,
    INVALID_PARAMS,
    MISSING_CAPABILITY,
    TASKS_EXTENSION,
    TRANSPORTS,
    _enable_tasks,
    _error,
    _http_post_raw,
    _make_client,
    _make_discovered,
    _oauth_env,
    _oauth_headers,
    _post,
    _require_error_code,
    _require_rate_limit_error,
    _result,
    _start_task,
    _tool_call,
)

@pytest.mark.parametrize("transport", TRANSPORTS)
def test_full_json_schema_2020_12(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        added = _tool_call(client, "test_registry_mutate", {"kind": "advanced_schema_tool", "op": "add", "id": "g8"})
        name = added.get("structuredContent", {}).get("name")
        names = {t.get("name") for t in _result(client.request("tools/list", {})).get("tools", [])}
        require(name in names, f"tool with advanced 2020-12 schema should register: {sorted(names)}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_resource_size(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        resources = _result(client.request("resources/list", {})).get("resources", [])
        require(any("size" in r for r in resources), f"at least one resource should expose size: {resources}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_rich_server_info(transport: str) -> None:
    client = _make_client(transport)
    try:
        client.configure_client({"roots": {}})
        result = _result(client.request("server/discover", {}))
        info = result.get("_meta", {}).get(
            "io.modelcontextprotocol/serverInfo", {}
        )
        require(any(k in info for k in ("title", "description", "websiteUrl", "icons")),
                 f"serverInfo should expose extended metadata: {info}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tool_meta(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        tools = _result(client.request("tools/list", {})).get("tools", [])
        meta_tool = next((t for t in tools if t.get("name") == "test_tool_metadata"), None)
        require(meta_tool is not None, "test_tool_metadata missing")
        require(isinstance(meta_tool.get("_meta"), dict), f"tool should expose _meta: {meta_tool}")
        require(meta_tool.get("execution", {}).get("taskSupport") == "optional",
                 f"test_tool_metadata should advertise taskSupport=optional: {meta_tool}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_experimental_capabilities(transport: str) -> None:
    client = _make_client(transport)
    try:
        client.configure_client({"roots": {}})
        caps = _result(client.request("server/discover", {})).get("capabilities", {})
        experimental = caps.get("experimental")
        require(isinstance(experimental, dict), f"capabilities.experimental should be advertisable: {caps}")
        require(isinstance(experimental.get("test.experimental"), dict), f"test experimental capability missing: {caps}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_typed_client_capabilities(transport: str) -> None:
    """test/client_capabilities reflects the per-request `_meta` clientCapabilities."""
    client = _make_client(transport)
    try:
        client.configure_client({
            "roots": {"listChanged": True},
            "sampling": {"tools": {}, "context": {}},
            "elicitation": {"form": {}, "url": {}},
            "extensions": {TASKS_EXTENSION: {}},
        })
        caps = _result(
            client.request(
                "test/client_capabilities",
                {"_meta": {"com.example/request": {"trace": 7}}},
            )
        )
        for key in ("roots", "sampling", "samplingTools", "elicitation", "tasks"):
            require(caps.get(key) is True, f"typed client capability {key} not detected: {caps}")
        require(
            caps.get("extensionMeta") == {"trace": 7},
            f"extension request metadata was not preserved: {caps}",
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_prompt_annotations_absent(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        prompts = _result(client.request("prompts/list", {})).get("prompts", [])
        require(prompts, "fixture should expose prompts")
        require(not [p for p in prompts if "annotations" in p],
                 f"Prompt.annotations is not part of this schema: {prompts}")
    finally:
        client.close()


# ===========================================================================
# Rate limiting (principal- and object-scoped)
# ===========================================================================


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_rate_limiting_principal(transport: str) -> None:
    client = _make_discovered(transport, env_extra={"MCP_TEST_ENABLE_RATE_LIMIT": "1"})
    try:
        first = _tool_call(client, "test_echo", {"message": "first"})
        require("content" in first, f"first tool call should succeed: {first}")

        second = client.request("tools/call", {"name": "test_echo", "arguments": {"message": "second"}})
        err = _require_rate_limit_error(second)
        code = err.get("code")
        require(code == -32000 or (-32099 <= code <= -32000), f"expected server error range, got: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_object_rate_limiting(transport: str) -> None:
    client = _make_discovered(transport, env_extra={"MCP_TEST_ENABLE_OBJECT_RATE_LIMIT": "1"})
    try:
        first = _tool_call(client, "test_echo", {"message": "first"})
        require("content" in first, f"object-limited first call should succeed: {first}")

        second = client.request("tools/call", {"name": "test_echo", "arguments": {"message": "second"}})
        err = _require_rate_limit_error(second)
        require("test_echo" in str(err.get("message", "")).lower(), f"expected object-specific message: {second}")

        other = _tool_call(client, "test_tool_metadata", {"message": "not limited"})
        require("content" in other, f"unlimited tool should still succeed: {other}")
    finally:
        client.close()


# ===========================================================================
# OAuth 2.0 protected-resource framework (HTTP only)
# ===========================================================================


def test_oauth_protected_resource_metadata() -> None:
    port = pick_free_port()
    client = HttpClient(DEFAULT_BIN, port, env_extra=_oauth_env(port))
    try:
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=2)
        conn.request("GET", "/.well-known/oauth-protected-resource", headers={"Accept": "application/json"})
        resp = conn.getresponse()
        status = resp.status
        body = resp.read().decode("utf-8")
        conn.close()
        require(status == 200, f"expected protected-resource metadata endpoint, got HTTP {status}")
        metadata = json.loads(body)
        require(metadata.get("resource") == f"http://127.0.0.1:{port}/mcp", f"resource metadata mismatch: {metadata}")
        require(metadata.get("authorization_servers") == ["https://auth.example.invalid"], f"authorization_servers mismatch: {metadata}")
        require("header" in metadata.get("bearer_methods_supported", []), f"bearer method missing: {metadata}")
    finally:
        client.close()


def test_oauth_challenges_and_scope_enforcement() -> None:
    port = pick_free_port()
    client = HttpClient(DEFAULT_BIN, port, env_extra=_oauth_env(port))
    try:
        client.configure_client({"roots": {}})
        # Missing token: server/discover gets an RFC 6750 challenge with the RFC
        # 9728 resource_metadata pointer.
        status, headers, _body = _post(client, "server/discover", {}, 7701, timeout_s=5.0)
        require(status == 401, f"missing token should be 401, got {status}")
        challenge = headers.get("www-authenticate", "")
        require("Bearer" in challenge and "resource_metadata=" in challenge, f"missing challenge metadata: {challenge}")

        client._extra_headers.update(_oauth_headers(port, scopes="mcp.read"))
        discover_server(client)

        # Global read scope permits read-only/list calls.
        listed = client.request("tools/list", {})
        require("result" in listed, f"read-scoped token should list tools: {listed}")

        # tools/call requires the per-method mcp.write scope -> HTTP 403 challenge.
        status, headers, _body = _post(client, "tools/call", {"name": "test_echo", "arguments": {}}, 7702, timeout_s=5.0)
        require(status == 403, f"missing write scope should be 403, got {status}")
        challenge = headers.get("www-authenticate", "")
        require("insufficient_scope" in challenge and "mcp.write" in challenge, f"insufficient_scope challenge mismatch: {challenge}")
    finally:
        client.close()


def test_custom_auth_challenge_rejects_header_injection() -> None:
    """Callback-provided WWW-Authenticate cannot inject response headers."""

    port = pick_free_port()
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(
        server_bin,
        port,
        env_extra={
            "MCP_TEST_AUTH_TOKEN": "expected",
            "MCP_TEST_AUTH_CHALLENGE": "Bearer\r\nX-Injected: yes",
        },
    )
    try:
        client.configure_client({"roots": {}})
        status, headers, body = client.raw_request("server/discover", {})
        require(status == 401, f"authentication denial must be 401: {body}")
        require(
            "x-injected" not in headers,
            f"callback challenge injected a response header: {headers}",
        )
        require(
            "www-authenticate" not in headers,
            f"unsafe challenge should be omitted: {headers}",
        )
        _require_error_code(json.loads(body), -32000)
    finally:
        client.close()


def test_oauth_audience_binding_and_task_principal_isolation() -> None:
    port = pick_free_port()
    client = HttpClient(DEFAULT_BIN, port, env_extra=_oauth_env(port), extra_headers=_oauth_headers(port, sub="alice"))
    try:
        _enable_tasks(client)
        discover_server(client)
        _enable_tasks(client)
        task_id = _start_task(client, "test_cancellable_sleep", {"totalMs": 400, "tickMs": 25, "emitProgress": False})

        # A different principal must not see another principal's task.
        client._extra_headers.update(_oauth_headers(port, sub="bob"))
        denied = client.request("tasks/get", {"taskId": task_id})
        _require_error_code(denied, INVALID_PARAMS)

        # The owning principal can read it.
        client._extra_headers.update(_oauth_headers(port, sub="alice"))
        allowed = client.request("tasks/get", {"taskId": task_id}, timeout_s=5.0)
        require("result" in allowed, f"owning principal should read its task: {allowed}")
    finally:
        client.close()

    bad_aud_port = pick_free_port()
    bad = HttpClient(
        DEFAULT_BIN,
        bad_aud_port,
        env_extra=_oauth_env(bad_aud_port),
        extra_headers=_oauth_headers(bad_aud_port, aud="http://wrong.example.invalid/mcp"),
    )
    try:
        bad.configure_client({"roots": {}})
        status, headers, _body = _post(bad, "server/discover", {}, 7703, timeout_s=5.0)
        require(status == 401, f"audience mismatch should be 401, got {status}")
        require("invalid_token" in headers.get("www-authenticate", ""), f"bad audience challenge mismatch: {headers}")
    finally:
        bad.close()


def test_oauth_declarative_tool_resource_prompt_scopes() -> None:
    port = pick_free_port()
    env = _oauth_env(port)
    env.update(
        {
            "MCP_TEST_OAUTH_TOOL_SCOPE_TEST_ECHO": "tool.echo",
            "MCP_TEST_OAUTH_RESOURCE_SCOPE_STATIC_TEXT": "resource.static",
            "MCP_TEST_OAUTH_PROMPT_SCOPE_TEST_HELLO": "prompt.hello",
        }
    )
    client = HttpClient(DEFAULT_BIN, port, env_extra=env, extra_headers=_oauth_headers(port, scopes="mcp.read mcp.write"))
    try:
        discover_server(client)

        status, headers, _body = _post(client, "tools/call", {"name": "test_echo", "arguments": {}}, 7710, timeout_s=5.0)
        require(status == 403, f"missing per-tool scope should be 403, got {status}")
        require("tool.echo" in headers.get("www-authenticate", ""), f"tool scope challenge missing: {headers}")

        client._extra_headers.update(_oauth_headers(port, scopes="mcp.read mcp.write tool.echo"))
        ok = client.request("tools/call", {"name": "test_echo", "arguments": {}})
        require("result" in ok, f"tool-specific scope should allow test_echo: {ok}")

        status, headers, _body = _post(client, "resources/read", {"uri": "test://static/text"}, 7711, timeout_s=5.0)
        require(status == 403, f"missing per-resource scope should be 403, got {status}")
        require("resource.static" in headers.get("www-authenticate", ""), f"resource scope challenge missing: {headers}")

        status, headers, _body = _post(client, "prompts/get", {"name": "test_hello", "arguments": {"name": "Ada"}}, 7712, timeout_s=5.0)
        require(status == 403, f"missing per-prompt scope should be 403, got {status}")
        require("prompt.hello" in headers.get("www-authenticate", ""), f"prompt scope challenge missing: {headers}")

        client._extra_headers.update(
            _oauth_headers(port, scopes="mcp.read mcp.write tool.echo resource.static prompt.hello")
        )
        resource = client.request("resources/read", {"uri": "test://static/text"})
        require("result" in resource, f"resource-specific scope should allow read: {resource}")
        prompt = client.request("prompts/get", {"name": "test_hello", "arguments": {"name": "Ada"}})
        require("result" in prompt, f"prompt-specific scope should allow prompt get: {prompt}")
    finally:
        client.close()


def test_oauth_custom_authorization_callback_runs_after_builtin_scope_checks() -> None:
    port = pick_free_port()
    env = _oauth_env(port)
    env["MCP_TEST_OAUTH_ADDITIONAL_DENY_METHOD"] = "tools/list"
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(server_bin, port, env_extra=env, extra_headers=_oauth_headers(port, scopes="mcp.read mcp.write"))
    try:
        discover_server(client)
        status, headers, body = client.raw_request("tools/list", {})
        require(status == 403, f"custom authorization denial must be HTTP 403: {status} {body}")
        require(body, f"custom authorization denial must carry a JSON-RPC body: {headers}")
        denied = json.loads(body)
        err = _error(denied)
        require("additional OAuth authorization" in err.get("message", ""), f"custom callback denial missing: {denied}")

        # Built-in method scopes still run before the custom callback. tools/call
        # is not denied by the callback and passes because the token has mcp.write.
        ok = client.request("tools/call", {"name": "test_echo", "arguments": {}})
        require("result" in ok, f"built-in OAuth policy should still allow scoped tools/call: {ok}")
    finally:
        client.close()


def test_oauth_custom_authentication_cannot_escalate_verified_scopes() -> None:
    """Callback claims cannot replace the JWT scope snapshot used by OAuth."""
    port = pick_free_port()
    env = _oauth_env(port)
    env["MCP_TEST_OAUTH_AUTHN_ADD_SCOPES"] = "mcp.write"
    client = HttpClient(
        DEFAULT_BIN,
        port,
        env_extra=env,
        extra_headers=_oauth_headers(port, scopes="mcp.read"),
    )
    try:
        discover_server(client)
        status, headers, _body = _post(
            client,
            "tools/call",
            {"name": "test_echo", "arguments": {}},
            7715,
            timeout_s=5.0,
        )
        require(
            status == 403,
            f"custom authentication callback escalated JWT scopes: {status}",
        )
        require(
            "mcp.write" in headers.get("www-authenticate", ""),
            f"missing verified-scope challenge after escalation attempt: {headers}",
        )
    finally:
        client.close()


def test_oauth_custom_authentication_cannot_replace_empty_scope_snapshot() -> None:
    """An OAuth token with no scopes must not inherit callback scopes."""
    port = pick_free_port()
    env = _oauth_env(port)
    env["MCP_TEST_OAUTH_REQUIRED_SCOPES"] = ""
    env["MCP_TEST_OAUTH_AUTHN_ADD_SCOPES"] = "mcp.write"
    client = HttpClient(
        DEFAULT_BIN,
        port,
        env_extra=env,
        extra_headers=_oauth_headers(port, scopes=""),
    )
    try:
        discover_server(client)
        status, headers, _body = _post(
            client,
            "tools/call",
            {"name": "test_echo", "arguments": {}},
            7716,
            timeout_s=5.0,
        )
        require(
            status == 403,
            f"custom authentication replaced empty JWT scopes: {status}",
        )
        require(
            "mcp.write" in headers.get("www-authenticate", ""),
            f"missing verified-scope challenge after empty-scope attempt: {headers}",
        )
    finally:
        client.close()


# ===========================================================================
# SEP-2243 HTTP header conflict detection
# ===========================================================================

def test_conflicting_duplicate_mcp_protocol_version_header_rejected() -> None:
    """Duplicate conflicting MCP-Protocol-Version headers return HEADER_MISMATCH (-32020)."""
    port = pick_free_port()
    client = HttpClient(DEFAULT_BIN, port)
    try:
        # Manually construct a request with duplicate conflicting headers
        req_body = json.dumps({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "server/discover",
            "params": {
                "_meta": {
                    META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                    META_CLIENT_INFO: {"name": "test", "version": "1.0"},
                    META_CLIENT_CAPABILITIES: {},
                }
            }
        }).encode("utf-8")
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        conn.putrequest("POST", "/mcp", skip_host=False, skip_accept_encoding=False)
        conn.putheader("Content-Type", "application/json")
        conn.putheader("Accept", "application/json, text/event-stream")
        conn.putheader("Mcp-Method", "server/discover")
        # Add two conflicting MCP-Protocol-Version headers
        conn.putheader("Mcp-Protocol-Version", PROTOCOL_VERSION)
        conn.putheader("Mcp-Protocol-Version", "2025-12-31")
        conn.putheader("Content-Length", str(len(req_body)))
        conn.endheaders()
        conn.send(req_body)
        resp = conn.getresponse()
        body = resp.read().decode("utf-8")
        result = json.loads(body)
        _require_error_code(result, HEADER_MISMATCH)
        require("Conflicting duplicate" in result["error"]["message"], f"should report duplicate header conflict: {result}")
    finally:
        client.close()


def test_conflicting_duplicate_sensitive_headers_rejected() -> None:
    """Authorization and Origin duplicates cannot be resolved ambiguously."""

    port = pick_free_port()
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(
        server_bin,
        port,
        env_extra={"MCP_TEST_AUTH_TOKEN": "expected"},
    )
    request_body = json.dumps(
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "server/discover",
            "params": {
                "_meta": {
                    META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                    META_CLIENT_INFO: {"name": "test", "version": "1.0"},
                    META_CLIENT_CAPABILITIES: {},
                }
            },
        }
    ).encode("utf-8")

    def send_duplicates(name: str, first: str, second: str) -> int:
        connection = http.client.HTTPConnection(
            "127.0.0.1", port, timeout=10
        )
        try:
            connection.putrequest("POST", "/mcp")
            connection.putheader("Content-Type", "application/json")
            connection.putheader(
                "Accept", "application/json, text/event-stream"
            )
            connection.putheader("Mcp-Method", "server/discover")
            connection.putheader(
                "Mcp-Protocol-Version", PROTOCOL_VERSION
            )
            connection.putheader(name, first)
            connection.putheader(name, second)
            connection.putheader("Content-Length", str(len(request_body)))
            connection.endheaders()
            connection.send(request_body)
            response = connection.getresponse()
            response.read()
            return response.status
        finally:
            connection.close()

    try:
        require(
            send_duplicates(
                "Authorization", "Bearer expected", "Bearer attacker"
            )
            == 400,
            "conflicting Authorization headers must be HTTP 400",
        )
        require(
            send_duplicates(
                "Origin",
                f"http://127.0.0.1:{port}",
                "https://attacker.invalid",
            )
            == 403,
            "conflicting Origin headers must be HTTP 403",
        )
    finally:
        client.close()


def test_malformed_or_duplicate_content_length_rejected() -> None:
    """Ambiguous HTTP message framing is rejected before JSON parsing."""

    port = pick_free_port()
    server_bin = os.environ.get("MCP_TEST_SERVER_BIN") or DEFAULT_BIN
    client = HttpClient(server_bin, port)
    request_body = json.dumps(
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "server/discover",
            "params": {
                "_meta": {
                    META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                    META_CLIENT_INFO: {"name": "test", "version": "1.0"},
                    META_CLIENT_CAPABILITIES: {},
                }
            },
        }
    ).encode("utf-8")

    def send_lengths(values: list[str]) -> int | None:
        connection = http.client.HTTPConnection(
            "127.0.0.1", port, timeout=10
        )
        try:
            connection.putrequest("POST", "/mcp")
            connection.putheader("Content-Type", "application/json")
            connection.putheader(
                "Accept", "application/json, text/event-stream"
            )
            connection.putheader("Mcp-Method", "server/discover")
            connection.putheader(
                "Mcp-Protocol-Version", PROTOCOL_VERSION
            )
            for value in values:
                connection.putheader("Content-Length", value)
            connection.endheaders()
            try:
                connection.send(request_body)
                response = connection.getresponse()
            except (
                BrokenPipeError,
                ConnectionAbortedError,
                ConnectionResetError,
                http.client.RemoteDisconnected,
            ):
                return None
            response.read()
            return response.status
        finally:
            connection.close()

    try:
        length = str(len(request_body))
        require(
            send_lengths([length, length]) == 400,
            "duplicate Content-Length headers must be HTTP 400",
        )
        require(
            send_lengths([f"+{length}"]) == 400,
            "signed Content-Length must be HTTP 400",
        )
        require(
            send_lengths(["not-a-number"]) in (None, 400),
            "malformed Content-Length must be rejected by the HTTP parser or "
            "application",
        )
    finally:
        client.close()


def test_http_responses_include_required_accept_post_header() -> None:
    """All HTTP responses include Accept-Post header per SEP-2243, JSON responses have correct Content-Type."""
    port = pick_free_port()
    client = HttpClient(DEFAULT_BIN, port)
    try:
        req_body = json.dumps({
            "jsonrpc": "2.0",
            "id": 1,
            "method": "server/discover",
            "params": {
                "_meta": {
                    META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                    META_CLIENT_INFO: {"name": "test", "version": "1.0"},
                    META_CLIENT_CAPABILITIES: {},
                }
            }
        }).encode("utf-8")
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        conn.request("POST", "/mcp", body=req_body, headers={
            "Content-Type": "application/json",
            "Accept": "application/json, text/event-stream",
            "Mcp-Method": "server/discover",
            "Mcp-Protocol-Version": PROTOCOL_VERSION,
        })
        resp = conn.getresponse()
        body = resp.read()
        result = json.loads(body)
        require("result" in result, f"expected successful discover response: {result}")
        # Check Accept-Post header exists and lists supported types
        accept_post = resp.getheader("Accept-Post")
        require(accept_post is not None, f"Accept-Post header missing from response")
        require("application/json" in accept_post, f"Accept-Post missing application/json: {accept_post}")
        require("text/event-stream" in accept_post, f"Accept-Post missing text/event-stream: {accept_post}")
        # Check Content-Type is correct JSON type with charset
        content_type = resp.getheader("Content-Type")
        require(content_type.startswith("application/json"), f"wrong Content-Type: {content_type}")
        require("charset=utf-8" in content_type.lower(), f"missing utf-8 charset in Content-Type: {content_type}")
        conn.close()
    finally:
        client.close()


# ===========================================================================
# SEP-2663 Tasks extension capability gating
# ===========================================================================

@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_operations_rejected_without_tasks_capability(transport: str) -> None:
    """tasks/get, tasks/update, tasks/cancel return MISSING_CAPABILITY (-32021) if client doesn't support tasks."""
    client = _make_client(transport)
    try:
        # Do NOT enable tasks extension in client capabilities
        client.configure_client({"roots": {}})
        discover_server(client)

        # All three task operations should be rejected
        get_res = client.request("tasks/get", {"taskId": "nonexistent"})
        _require_error_code(get_res, MISSING_CAPABILITY)
        require("tasks extension" in _error(get_res).get("message", ""), f"tasks/get error should mention missing capability: {get_res}")

        update_res = client.request("tasks/update", {"taskId": "nonexistent"})
        _require_error_code(update_res, MISSING_CAPABILITY)
        require("tasks extension" in _error(update_res).get("message", ""), f"tasks/update error should mention missing capability: {update_res}")

        cancel_res = client.request("tasks/cancel", {"taskId": "nonexistent"})
        _require_error_code(cancel_res, MISSING_CAPABILITY)
        require("tasks extension" in _error(cancel_res).get("message", ""), f"tasks/cancel error should mention missing capability: {cancel_res}")
    finally:
        client.close()
