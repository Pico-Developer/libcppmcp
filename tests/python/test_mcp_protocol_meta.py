# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""MCP 2026-07-28 coverage for the stateless protocol envelope.

Verifies server/discover capability shape, serverInfo in results, and strict
per-request `_meta` validation: protocol version presence/support, params and
_meta object shape, and optional-but-validated clientInfo.
"""

import base64
import json

import pytest

from _harness import (
    BaseClient,
    HttpClient,
    META_CLIENT_CAPABILITIES,
    META_CLIENT_INFO,
    META_LOG_LEVEL,
    META_PROTOCOL_VERSION,
    PROTOCOL_VERSION,
    require,
    routing_header_value,
)
from _harness.integration import (
    HEADER_MISMATCH,
    INVALID_PARAMS,
    INVALID_REQUEST,
    TASKS_EXTENSION,
    UNSUPPORTED_VERSION,
    _http_post_raw,
    _make_client,
    _make_discovered,
    _raw_tools_list_with_meta,
    _require_error_code,
    _result,
    _tool_call,
)

def test_discover_capability_shape(client: BaseClient) -> None:
    """server/discover: supportedVersions, capability shape, serverInfo, extensions."""
    client.configure_client({"roots": {}})
    result = _result(client.request("server/discover", {}))
    require(result.get("resultType") == "complete", f"discover must carry resultType=complete: {result}")
    require(result.get("ttlMs") == 0, f"discover must carry ttlMs=0: {result}")
    require(result.get("cacheScope") == "public", f"discover cacheScope must be public: {result}")
    require(PROTOCOL_VERSION in result.get("supportedVersions", []),
             f"server/discover must advertise {PROTOCOL_VERSION}: {result}")
    caps = result.get("capabilities", {})
    for k in ("tools", "resources", "prompts", "completions"):
        require(k in caps, f"capabilities missing {k}: {caps}")
    require("logging" not in caps, f"removed capability must not be advertised: {caps}")
    require("roots" not in caps, f"server must not advertise client-owned roots: {caps}")
    require(isinstance(caps.get("extensions", {}).get(TASKS_EXTENSION), dict),
             f"discover must advertise the tasks extension: {caps}")
    require("serverInfo" not in result,
            f"serverInfo is result metadata, not a top-level field: {result}")
    info = result.get("_meta", {}).get(
        "io.modelcontextprotocol/serverInfo", {}
    )
    require(isinstance(info.get("name"), str) and info.get("name"), f"serverInfo.name missing: {info}")
    require(isinstance(info.get("version"), str) and info.get("version"), f"serverInfo.version missing: {info}")


@pytest.mark.parametrize(
    ("method", "params"),
    [
        ("tools/list", {}),
        ("resources/list", {}),
        ("resources/templates/list", {}),
        ("prompts/list", {}),
    ],
)
def test_success_results_include_server_info(
    discovered_client: BaseClient, method: str, params: dict
) -> None:
    """Every successful result SHOULD carry the server's implementation metadata."""
    result = _result(discovered_client.request(method, params))
    info = result.get("_meta", {}).get(
        "io.modelcontextprotocol/serverInfo", {}
    )
    require(
        isinstance(info.get("name"), str) and bool(info.get("name")),
        f"{method} result missing _meta serverInfo.name: {result}",
    )
    require(
        isinstance(info.get("version"), str) and bool(info.get("version")),
        f"{method} result missing _meta serverInfo.version: {result}",
    )


def test_missing_protocol_version_rejected(discovered_client: BaseClient) -> None:
    """A non-discover request without the `_meta` protocol version is -32602."""
    # Bypass _inject_meta with a raw request lacking the version.
    discovered_client._send({"jsonrpc": "2.0", "id": "no-pv", "method": "tools/list", "params": {}})
    resp = discovered_client._wait_response("no-pv", timeout_s=5.0)
    _require_error_code(resp, INVALID_PARAMS)


def test_unsupported_protocol_version_rejected(discovered_client: BaseClient) -> None:
    """An unsupported `_meta` protocol version is -32022."""
    if isinstance(discovered_client, HttpClient):
        # The HTTP helper mirrors the current protocol in
        # MCP-Protocol-Version by default; align it with the intentionally
        # bad body version so the server reaches the unsupported-version
        # check instead of rejecting a header/body mismatch first.
        discovered_client._extra_headers["MCP-Protocol-Version"] = "1999-01-01"
    discovered_client._send({
        "jsonrpc": "2.0",
        "id": "bad-pv",
        "method": "tools/list",
        "params": {
            "_meta": {
                META_PROTOCOL_VERSION: "1999-01-01",
                META_CLIENT_CAPABILITIES: {},
            }
        },
    })
    if isinstance(discovered_client, HttpClient):
        discovered_client._extra_headers.pop("MCP-Protocol-Version", None)
    resp = discovered_client._wait_response("bad-pv", timeout_s=5.0)
    _require_error_code(resp, UNSUPPORTED_VERSION)
    data = resp.get("error", {}).get("data", {})
    require(data.get("requested") == "1999-01-01", f"unsupported-version requested shape wrong: {resp}")
    require(PROTOCOL_VERSION in data.get("supported", []), f"unsupported-version supported shape wrong: {resp}")


def test_missing_params_object_rejected(discovered_client: BaseClient) -> None:
    """A request without a params object is -32600 Invalid Request."""
    discovered_client._send({"jsonrpc": "2.0", "id": "no-params", "method": "tools/list"})
    resp = discovered_client._wait_response("no-params", timeout_s=5.0)
    _require_error_code(resp, INVALID_REQUEST)


def test_missing_meta_object_rejected(discovered_client: BaseClient) -> None:
    """A request with params but no _meta object is -32602 Invalid Params."""
    discovered_client._send({"jsonrpc": "2.0", "id": "no-meta", "method": "tools/list", "params": {}})
    resp = discovered_client._wait_response("no-meta", timeout_s=5.0)
    _require_error_code(resp, INVALID_PARAMS)


def test_missing_optional_client_info_accepted(discovered_client: BaseClient) -> None:
    """clientInfo is optional when required request metadata is present."""
    params = {"_meta": {
        META_PROTOCOL_VERSION: PROTOCOL_VERSION,
        META_CLIENT_CAPABILITIES: {},
    }}
    discovered_client._send({"jsonrpc": "2.0", "id": "no-client-info", "method": "tools/list", "params": params})
    resp = discovered_client._wait_response("no-client-info", timeout_s=5.0)
    require("result" in resp, f"request without optional clientInfo failed: {resp}")
    require(isinstance(resp["result"].get("tools"), list), f"tools/list result shape wrong: {resp}")


def test_invalid_client_info_rejected(discovered_client: BaseClient) -> None:
    """A supplied clientInfo must be an Implementation with name and version."""
    invalid_values = [
        "not-an-object",
        {},
        {"version": "1.0"},
        {"name": "test"},
        {"name": 7, "version": "1.0"},
        {"name": "test", "version": "1.0", "description": False},
        {"name": "test", "version": "1.0", "icons": [{"theme": "dark"}]},
    ]
    for index, client_info in enumerate(invalid_values):
        response = _raw_tools_list_with_meta(
            discovered_client,
            f"invalid-client-info-{index}",
            {
                META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                META_CLIENT_INFO: client_info,
                META_CLIENT_CAPABILITIES: {},
            },
        )
        _require_error_code(response, INVALID_PARAMS)


def test_empty_client_info_strings_match_schema(discovered_client: BaseClient) -> None:
    """Implementation requires string fields but does not impose minLength."""
    response = _raw_tools_list_with_meta(
        discovered_client,
        "empty-client-info-strings",
        {
            META_PROTOCOL_VERSION: PROTOCOL_VERSION,
            META_CLIENT_INFO: {"name": "", "version": ""},
            META_CLIENT_CAPABILITIES: {},
        },
    )
    require("result" in response, f"schema-valid empty Implementation failed: {response}")


def test_missing_client_capabilities_rejected(discovered_client: BaseClient) -> None:
    """A request with _meta but no clientCapabilities is -32602 Invalid Params."""
    params = {"_meta": {
        META_PROTOCOL_VERSION: PROTOCOL_VERSION,
        META_CLIENT_INFO: {"name": "test", "version": "1.0"},
    }}
    discovered_client._send({"jsonrpc": "2.0", "id": "no-caps", "method": "tools/list", "params": params})
    resp = discovered_client._wait_response("no-caps", timeout_s=5.0)
    _require_error_code(resp, INVALID_PARAMS)


def test_malformed_client_capabilities_rejected(discovered_client: BaseClient) -> None:
    """Known capabilities and extension settings retain their object shapes."""
    invalid_values = [
        {"roots": True},
        {"sampling": {"tools": True}},
        {"sampling": {"context": []}},
        {"elicitation": {"form": False}},
        {"experimental": {"feature": True}},
        {"extensions": {"io.modelcontextprotocol/tasks": True}},
        {"extensions": {"missing-prefix": {}}},
    ]
    for index, capabilities in enumerate(invalid_values):
        response = _raw_tools_list_with_meta(
            discovered_client,
            f"invalid-capabilities-{index}",
            {
                META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                META_CLIENT_INFO: {"name": "test", "version": "1.0"},
                META_CLIENT_CAPABILITIES: capabilities,
            },
        )
        _require_error_code(response, INVALID_PARAMS)


def test_open_client_capability_set_accepts_unknown_fields(
    discovered_client: BaseClient,
) -> None:
    """ClientCapabilities is open to implementation-defined top-level keys."""
    response = _raw_tools_list_with_meta(
        discovered_client,
        "custom-client-capability",
        {
            META_PROTOCOL_VERSION: PROTOCOL_VERSION,
            META_CLIENT_CAPABILITIES: {"com.example/custom": True},
        },
    )
    require("result" in response, f"custom client capability was rejected: {response}")


def test_invalid_progress_tokens_rejected(discovered_client: BaseClient) -> None:
    """RequestMetaObject permits only string and integer progress tokens."""
    for index, token in enumerate([False, 1.5, [], {}]):
        response = _raw_tools_list_with_meta(
            discovered_client,
            f"invalid-progress-token-{index}",
            {
                META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                META_CLIENT_CAPABILITIES: {},
                "progressToken": token,
            },
        )
        _require_error_code(response, INVALID_PARAMS)


def test_invalid_request_meta_key_rejected(discovered_client: BaseClient) -> None:
    """Request `_meta` keys must follow the normative two-segment grammar."""
    response = _raw_tools_list_with_meta(
        discovered_client,
        "invalid-meta-key",
        {
            META_PROTOCOL_VERSION: PROTOCOL_VERSION,
            META_CLIENT_CAPABILITIES: {},
            "bad key": "value",
        },
    )
    _require_error_code(response, INVALID_PARAMS)


def test_http_invalid_request_metadata_is_bad_request() -> None:
    """Malformed required request metadata maps to HTTP 400 and -32602."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        payload = {
            "jsonrpc": "2.0",
            "id": "invalid-http-meta",
            "method": "tools/list",
            "params": {
                "_meta": {
                    META_PROTOCOL_VERSION: PROTOCOL_VERSION,
                    META_CLIENT_CAPABILITIES: {},
                    "progressToken": False,
                }
            },
        }
        status, _headers, body = client._http_post(payload)
        require(status == 400, f"invalid request metadata was not HTTP 400: {status}; {body}")
        _require_error_code(json.loads(body), INVALID_PARAMS)
    finally:
        client.close()


def test_invalid_log_level_rejected(discovered_client: BaseClient) -> None:
    """A request with invalid logLevel value is -32602 Invalid Params."""
    params = {"_meta": {
        META_PROTOCOL_VERSION: PROTOCOL_VERSION,
        META_CLIENT_INFO: {"name": "test", "version": "1.0"},
        META_CLIENT_CAPABILITIES: {},
        META_LOG_LEVEL: "invalid-level",
    }}
    discovered_client._send({"jsonrpc": "2.0", "id": "bad-loglevel", "method": "tools/list", "params": params})
    resp = discovered_client._wait_response("bad-loglevel", timeout_s=5.0)
    _require_error_code(resp, INVALID_PARAMS)


def test_discover_requires_meta(discovered_client: BaseClient) -> None:
    """server/discover is not exempt from _meta validation; missing _meta returns error."""
    # Create a fresh undiscovered client to test discover validation
    client = _make_client("stdio" if not isinstance(discovered_client, HttpClient) else "http")
    try:
        # Send server/discover without _meta
        client._send({"jsonrpc": "2.0", "id": "discover-no-meta", "method": "server/discover", "params": {}})
        resp = client._wait_response("discover-no-meta", timeout_s=5.0)
        _require_error_code(resp, INVALID_PARAMS)
    finally:
        client.close()


def test_http_header_mismatch_rejected() -> None:
    """SEP-2243: contradicting MCP-Protocol-Version / Mcp-Method headers are rejected."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        client._extra_headers["MCP-Protocol-Version"] = "1999-01-01"
        resp = client.request("tools/list", {})
        client._extra_headers.pop("MCP-Protocol-Version", None)
        require(resp.get("error", {}).get("code") in (HEADER_MISMATCH, UNSUPPORTED_VERSION),
                 f"contradicting MCP-Protocol-Version header should be rejected: {resp}")

        client._extra_headers["Mcp-Method"] = "tools/call"
        resp = client.request("tools/list", {})
        client._extra_headers.pop("Mcp-Method", None)
        _require_error_code(resp, HEADER_MISMATCH)
    finally:
        client.close()


def test_http_required_standard_headers_rejected() -> None:
    """SEP-2243: missing MCP-Protocol-Version / Mcp-Method / Mcp-Name are HeaderMismatch."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        params = client._inject_meta("tools/list", {})
        payload = {"jsonrpc": "2.0", "id": "missing-version", "method": "tools/list", "params": params}
        base_headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
        status, _headers, body = _http_post_raw(client._port, payload, {**base_headers, "Mcp-Method": "tools/list"})
        require(status == 400, f"missing protocol header should be HTTP 400: {status}; body={body}")
        _require_error_code(body, HEADER_MISMATCH)

        status, _headers, body = _http_post_raw(
            client._port,
            payload,
            {**base_headers, "MCP-Protocol-Version": PROTOCOL_VERSION},
        )
        require(status == 400, f"missing method header should be HTTP 400: {status}; body={body}")
        _require_error_code(body, HEADER_MISMATCH)

        call_params = client._inject_meta("tools/call", {"name": "test_echo", "arguments": {}})
        call_payload = {"jsonrpc": "2.0", "id": "missing-name", "method": "tools/call", "params": call_params}
        status, _headers, body = _http_post_raw(
            client._port,
            call_payload,
            {
                **base_headers,
                "MCP-Protocol-Version": PROTOCOL_VERSION,
                "Mcp-Method": "tools/call",
            },
        )
        require(status == 400, f"missing name header should be HTTP 400: {status}; body={body}")
        _require_error_code(body, HEADER_MISMATCH)
    finally:
        client.close()


def test_http_mcp_param_headers_validated() -> None:
    """SEP-2243: x-mcp-header parameters are required, decoded, and compared to body values."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        args = {
            "region": "us-west1",
            "count": 42,
            "enabled": True,
            "text": " padded value ",
            "nested": {"label": "inside"},
        }
        headers = {
            "Mcp-Param-Region": "us-west1",
            "Mcp-Param-Count": "42",
            "Mcp-Param-Enabled": "true",
            "Mcp-Param-Text": routing_header_value(" padded value "),
            "Mcp-Param-Nested-Label": "inside",
        }
        client._extra_headers.update(headers)
        result = _tool_call(client, "test_header_params", args)
        client._extra_headers.clear()
        require(result.get("structuredContent", {}).get("arguments", {}).get("text") == " padded value ",
                 f"header-param tool should succeed with decoded headers: {result}")

        client._extra_headers.update({**headers, "Mcp-Param-Region": "eu-west1"})
        resp = client.request("tools/call", {"name": "test_header_params", "arguments": args})
        client._extra_headers.clear()
        _require_error_code(resp, HEADER_MISMATCH)

        missing = dict(headers)
        missing.pop("Mcp-Param-Region")
        client._extra_headers.update(missing)
        resp = client.request("tools/call", {"name": "test_header_params", "arguments": args})
        client._extra_headers.clear()
        _require_error_code(resp, HEADER_MISMATCH)

        malformed = dict(headers)
        malformed["Mcp-Param-Text"] = "=?base64?not!!!?="
        client._extra_headers.update(malformed)
        resp = client.request("tools/call", {"name": "test_header_params", "arguments": args})
        client._extra_headers.clear()
        _require_error_code(resp, HEADER_MISMATCH)

        client._extra_headers["Mcp-Param-Unknown"] = "ignored"
        result = _tool_call(client, "test_echo", {"a": 1})
        client._extra_headers.clear()
        require(result.get("structuredContent", {}).get("arguments", {}).get("a") == 1,
                 f"unknown Mcp-Param headers should be ignored: {result}")

        # SEP-2243 sentinel encoding uses STANDARD base64 (RFC 4648 §4). A value
        # that requires encoding (non-ASCII) and whose UTF-8 bytes produce `/`
        # and `=` padding in standard base64 must round-trip. "ÿÿ" encodes to
        # "w7/Dvw==" (contains `/` and padding).
        special_chars = "\u00ff\u00ff"  # "ÿÿ"
        special_headers = {
            "Mcp-Param-Region": "us-west1",
            "Mcp-Param-Count": "42",
            "Mcp-Param-Enabled": "true",
            "Mcp-Param-Nested-Label": "inside",
            "Mcp-Param-Text": routing_header_value(special_chars),
        }
        client._extra_headers.update(special_headers)
        result = _tool_call(client, "test_header_params", {**args, "text": special_chars})
        client._extra_headers.clear()
        require(result.get("structuredContent", {}).get("arguments", {}).get("text") == special_chars,
                 f"standard-base64 special character decoding failed: {result}")
        # The sentinel body is STANDARD base64: standard alphabet (+/) with `=`
        # padding, NOT base64url.
        import base64 as _b64
        expected_sentinel = "=?base64?" + _b64.b64encode(special_chars.encode("utf-8")).decode("ascii") + "?="
        require(special_headers["Mcp-Param-Text"] == expected_sentinel,
                 f"sentinel must use standard base64: {special_headers['Mcp-Param-Text']} != {expected_sentinel}")
        require("/" in special_headers["Mcp-Param-Text"],
                 f"expected standard-base64 '/' in sentinel: {special_headers['Mcp-Param-Text']}")
    finally:
        client._extra_headers.clear()
        client.close()
