#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Unified feature test runner for the `examples/bash_shell/server` server.

Goals:
- Single test file that exercises the server end-to-end.
- By default (no args), runs the same feature suite over *all* transport modes.

Transports covered:
- `stdio` (JSON-RPC on stdin/stdout)
- `http` (POST requests; notifications arrive on the request's own SSE response
  stream or on a `subscriptions/listen` stream)

This suite targets the stateless MCP protocol (2026-07-28). The transport
plumbing (`StdioClient`, `HttpClient`, `BaseClient`, `_discover_bash`, ...) is
reused from `test_test_mcp_server` so the bash server tests share the exact
same stateless framing (per-request `_meta`, POST-only HTTP, SEP-2243 routing
headers, `server/discover`, tasks-extension gating, `subscriptions/listen`).
"""

# ======================================================================
# Imports
# ======================================================================

import argparse
import base64
import os
import sys
import tempfile
import time

import pytest

from _harness import (
    PROTOCOL_VERSION,
    HttpClient,
    StdioClient,
    TestFailure,
    BaseClient,
    now,
    native_binary,
    pick_free_port,
    poll_task,
    require,
)


# ======================================================================
# Configuration
# ======================================================================

def _default_server_bin() -> str:
    """Return the packaged `mcp_bash_server` binary from out/."""

    return str(native_binary("mcp_bash_server"))


DEFAULT_BIN = _default_server_bin()


# Global verbosity flag (set by CLI).
_VERBOSE = False


def _vlog(msg: str) -> None:
    """Print a verbose log line when `--verbose` is enabled."""
    if _VERBOSE:
        print(msg, flush=True)


def _stage(title: str) -> None:
    """Print a visible stage header when `--verbose` is enabled."""
    if _VERBOSE:
        print("\n" + "=" * 70, flush=True)
        print(f"{title}", flush=True)
        print("=" * 70, flush=True)


# ======================================================================
# Small helpers
# ======================================================================

def _require_rpc_error(resp: dict, code: int) -> None:
    """Assert a JSON-RPC response contains an error with `code`."""
    err = resp.get("error", {})
    require(err.get("code") == code, f"Expected JSON-RPC error {code}, got: {resp}")


def _parse_tool_result(resp: dict) -> dict:
    """Return the Tool's machine-readable structuredContent object."""
    require("result" in resp, f"tools/call missing result: {resp}")
    result = resp["result"]
    require("content" in result and isinstance(result["content"], list) and result["content"], f"tools/call missing content: {resp}")
    text = result["content"][0].get("text", "")
    require(isinstance(text, str) and text, f"tools/call content[0].text missing: {resp}")
    structured = result.get("structuredContent")
    require(
        isinstance(structured, dict),
        f"tools/call structuredContent object missing: {result!r}",
    )
    return structured


def _percent_encode_path(s: str) -> str:
    """Match the server's percent-encoding rules for resource URIs.

    Unreserved chars and '/' pass through. Everything else becomes %XX (uppercase).
    """
    out = []
    for b in s.encode("utf-8"):
        c = chr(b)
        unreserved = (
            ("a" <= c <= "z")
            or ("A" <= c <= "Z")
            or ("0" <= c <= "9")
            or c in "-._~"
        )
        if unreserved or c == "/":
            out.append(c)
        else:
            out.append(f"%{b:02X}")
    return "".join(out)


# ======================================================================
# Tool-call helpers (stateless)
# ======================================================================

def _tool_call(client: BaseClient, name: str, arguments: dict, *, progress_token: str | None = None) -> dict:
    """Wrapper around `tools/call` that:
    - raises on MCP `isError`
    - returns the machine-readable `result.structuredContent`
    """
    params: dict = {"name": name, "arguments": arguments}
    if progress_token is not None:
        params["_meta"] = {"progressToken": progress_token}
    resp = client.request("tools/call", params)
    if resp.get("result", {}).get("isError"):
        text = resp.get("result", {}).get("content", [{}])[0].get("text", "")
        raise TestFailure(f"tools/call {name} returned isError: {text}")
    return _parse_tool_result(resp)


def _tool_call_expect_is_error(client: BaseClient, name: str, arguments: dict, expected_substr: str) -> None:
    """Call a tool expecting an error and assert the message contains `expected_substr`."""
    resp = client.request("tools/call", {"name": name, "arguments": arguments})
    result = resp.get("result", {})
    require(result.get("isError") is True, f"Expected tools/call {name} to return isError: {resp}")
    text = result.get("content", [{}])[0].get("text", "")
    require(expected_substr in text, f"Error message mismatch for {name}: expected to contain {expected_substr!r}, got {text!r}")


def _tool_call_expect_is_error_any(client: BaseClient, name: str, arguments: dict, expected_substrs: list[str]) -> None:
    """Call a tool expecting an error and assert the message contains one of `expected_substrs`."""
    resp = client.request("tools/call", {"name": name, "arguments": arguments})
    result = resp.get("result", {})
    require(result.get("isError") is True, f"Expected tools/call {name} to return isError: {resp}")
    text = result.get("content", [{}])[0].get("text", "")
    require(any(s in text for s in expected_substrs), f"Error message mismatch for {name}: expected one of {expected_substrs!r}, got {text!r}")


def _start_task(client: BaseClient, name: str, arguments: dict) -> str:
    """Start a task-augmented tool call and return its taskId.

    The server runs a tool as a task (resultType:"task") when the client has
    declared the tasks extension AND the tool's taskSupport is optional/required
    (shell_execute is optional). There is no `task` param on tools/call.
    """
    resp = client.request("tools/call", {"name": name, "arguments": arguments})
    result = resp.get("result", {})
    require(result.get("resultType") == "task", f"expected CreateTaskResult (resultType:task): {resp}")
    task_id = result.get("taskId")
    require(isinstance(task_id, str) and task_id, f"CreateTaskResult missing taskId: {resp}")
    return task_id


# ======================================================================
# Feature tests (transport-independent)
# ======================================================================

def _discover_bash(client: BaseClient, extra_capabilities: dict | None = None) -> dict:
    """Stateless discovery for the bash server.

    Configures per-request `_meta` client identity, then calls
    `server/discover` and validates the bash server's own discovery contract
    (it advertises bash-specific instructions).
    """
    capabilities = {"roots": {}}
    if extra_capabilities:
        capabilities.update(extra_capabilities)
    client.configure_client(capabilities)
    resp = client.request("server/discover", {})
    require("result" in resp, f"server/discover missing result: {resp}")
    result = resp["result"]
    require(result.get("resultType") == "complete", f"server/discover resultType missing: {result}")
    require(result.get("ttlMs") == 0, f"server/discover ttlMs missing: {result}")
    require(result.get("cacheScope") == "public", f"server/discover cacheScope missing: {result}")
    require(
        PROTOCOL_VERSION in result.get("supportedVersions", []),
        f"server/discover must advertise {PROTOCOL_VERSION}: {result}",
    )
    caps = result.get("capabilities", {})
    for k in ("tools", "resources", "prompts"):
        require(k in caps, f"server/discover capabilities missing {k}: {caps}")
    require("logging" not in caps, f"removed capability must not be advertised: {caps}")
    require("roots" not in caps, f"server capabilities must not advertise client-owned roots: {caps}")
    require(
        isinstance(caps.get("extensions", {}).get("io.modelcontextprotocol/tasks"), dict),
        f"server/discover must advertise the tasks extension: {caps}",
    )
    return result


def _test_discover(client: BaseClient) -> None:
    """Validate `server/discover` capability shape for the bash server."""
    _stage("TEST: server/discover")
    # `_discover_bash` configures the per-request `_meta` client identity and
    # asserts the stateless discovery contract.
    result = _discover_bash(client)
    caps = result.get("capabilities", {})
    require("logging" not in caps, f"removed capability must not be advertised: {caps}")
    require("roots" not in caps, f"server capabilities must not advertise client-owned roots: {caps}")
    # The bash server advertises bash-specific instructions.
    require("bash" in str(result.get("instructions", "")).lower(), f"bash server should advertise bash instructions: {result}")


def _test_tools_list(client: BaseClient) -> None:
    """Validate tools/list includes expected tool names."""
    _stage("TEST: tools/list")
    resp = client.request("tools/list", {})
    tools = resp.get("result", {}).get("tools", [])
    names = {t.get("name") for t in tools}
    for expected in {"shell_create", "shell_execute", "shell_close", "shell_list"}:
        require(expected in names, f"tools/list missing {expected}; got={sorted(names)}")
    require("shell_execute_async" not in names, f"shell_execute_async should be replaced by task-augmented shell_execute; got={sorted(names)}")
    # shell_execute advertises task support so deferred execution runs as a task.
    execute = next((t for t in tools if t.get("name") == "shell_execute"), {})
    require(execute.get("execution", {}).get("taskSupport") == "optional", f"shell_execute should advertise taskSupport=optional: {execute}")


def _test_pagination(client: BaseClient) -> None:
    """Validate cursor-based pagination for tools/prompts/resources list methods."""
    _stage("TEST: pagination (cursor)")
    # tools/list pagination
    resp_tools_0 = client.request("tools/list", {})
    tools_0 = resp_tools_0.get("result", {}).get("tools", [])
    resp_tools_lim = client.request("tools/list", {"limit": 1})
    tools_lim = resp_tools_lim.get("result", {}).get("tools", [])
    if len(tools_0) > 1:
        require(len(tools_lim) == 1, f"tools/list limit did not apply: full={len(tools_0)} lim={len(tools_lim)}")
        cursor = resp_tools_lim.get("result", {}).get("nextCursor")
        require(isinstance(cursor, str) and cursor.startswith("mcp-offset:"), f"tools/list nextCursor must be opaque: {resp_tools_lim!r}")
        tools_1 = client.request("tools/list", {"cursor": cursor}).get("result", {}).get("tools", [])
        require(isinstance(tools_1, list), f"tools/list returned cursor invalid shape: {tools_1!r}")

    # prompts/list pagination
    resp_prompts_0 = client.request("prompts/list", {})
    prompts_0 = resp_prompts_0.get("result", {}).get("prompts", [])
    resp_prompts_lim = client.request("prompts/list", {"limit": 1})
    prompts_lim = resp_prompts_lim.get("result", {}).get("prompts", [])
    if len(prompts_0) > 1:
        require(len(prompts_lim) == 1, f"prompts/list limit did not apply: full={len(prompts_0)} lim={len(prompts_lim)}")
        cursor = resp_prompts_lim.get("result", {}).get("nextCursor")
        require(isinstance(cursor, str) and cursor.startswith("mcp-offset:"), f"prompts/list nextCursor must be opaque: {resp_prompts_lim!r}")

    # resources/list pagination (requires at least a couple of resources)
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")
    with tempfile.TemporaryDirectory(prefix="mcp_shell_pagination_") as td:
        for name in ("a.txt", "b.txt", "c.txt"):
            with open(os.path.join(td, name), "w", encoding="utf-8") as fp:
                fp.write(name)
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})
        resp_res_0 = client.request("resources/list", {})
        res_0 = resp_res_0.get("result", {}).get("resources", [])
        require(len(res_0) >= 2, f"resources/list did not return enough items to test pagination: {len(res_0)}")

        resp_res_lim = client.request("resources/list", {"limit": 1})
        res_lim = resp_res_lim.get("result", {}).get("resources", [])
        require(len(res_lim) == 1, f"resources/list limit did not apply: full={len(res_0)} lim={len(res_lim)}")
        cursor = resp_res_lim.get("result", {}).get("nextCursor")
        require(isinstance(cursor, str) and cursor.startswith("mcp-offset:"), f"resources/list nextCursor must be opaque: {resp_res_lim!r}")
    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resource_templates_list(client: BaseClient) -> None:
    """Validate resources/templates/list returns the registered templates."""
    _stage("TEST: resources/templates/list")
    resp = client.request("resources/templates/list", {})
    templates = resp.get("result", {}).get("resourceTemplates", [])
    require(isinstance(templates, list), f"resources/templates/list invalid shape: {resp}")

    # Must contain our shell file template.
    shell_t = None
    for t in templates:
        if t.get("name") == "shell_file":
            shell_t = t
            break
    require(shell_t is not None, f"resources/templates/list missing shell_file template: {templates}")
    require(shell_t.get("uriTemplate") == "shell://{shellId}{path}", f"uriTemplate mismatch: {shell_t}")

    require("arguments" not in shell_t, f"resource template arguments must not be emitted in this schema: {shell_t}")

    resp_lim = client.request("resources/templates/list", {"limit": 1})
    cursor = resp_lim.get("result", {}).get("nextCursor")
    if cursor:
        templates_1 = client.request("resources/templates/list", {"cursor": cursor}).get("result", {}).get("resourceTemplates", [])
        require(isinstance(templates_1, list), f"resources/templates/list cursor invalid shape")


def _test_prompts(client: BaseClient) -> None:
    """Validate prompts/list and a basic prompts/get response."""
    _stage("TEST: prompts/list + prompts/get")
    resp = client.request("prompts/list", {})
    prompts = resp.get("result", {}).get("prompts", [])
    names = {p.get("name") for p in prompts}
    for expected in {"analyze_output", "system_info_script", "shell_usage_guide", "shell_resources_guide", "shell_prompt_template"}:
        require(expected in names, f"prompts/list missing {expected}; got={sorted(names)}")
    require("shell_async_guide" not in names, f"shell_async_guide should be replaced by task guidance; got={sorted(names)}")

    # Basic shape checks for prompts/get
    resp = client.request("prompts/get", {"name": "analyze_output", "arguments": {"output": "bash: foo: command not found"}})
    result = resp.get("result", {})
    require("messages" in result and isinstance(result["messages"], list) and result["messages"], f"prompts/get returned no messages: {resp}")


def _test_prompts_error_paths(client: BaseClient) -> None:
    """Validate prompts/get handles unknown prompts and bad args gracefully."""
    _stage("TEST: prompts/get error paths")
    # Unknown prompt name should be a JSON-RPC invalid params error.
    resp = client.request("prompts/get", {"name": "prompt_does_not_exist", "arguments": {}})
    _require_rpc_error(resp, -32602)

    # Missing required arguments may be treated as invalid params.
    # Be tolerant if the server chooses to provide a default message instead.
    resp2 = client.request("prompts/get", {"name": "analyze_output", "arguments": {}})
    if "error" in resp2:
        _require_rpc_error(resp2, -32602)
    else:
        msgs = resp2.get("result", {}).get("messages", [])
        require(isinstance(msgs, list), f"prompts/get missing-args returned unexpected shape: {resp2}")


def _test_completion(client: BaseClient) -> None:
    """Validate completion/complete returns suggestions for the analyze_output prompt."""
    _stage("TEST: completion/complete")
    resp = client.request(
        "completion/complete",
        {
            "ref": {"type": "ref/prompt", "name": "analyze_output"},
            "argument": {"name": "output", "value": ""},
        },
    )
    completion = resp.get("result", {}).get("completion", {})
    values = completion.get("values", [])
    require(isinstance(values, list) and values, f"completion/complete returned no values: {resp}")


def _test_tool_error_paths(client: BaseClient) -> None:
    """Validate common error paths (unknown tool, bad args) do not crash the server."""
    _stage("TEST: error paths")
    # Unknown tool
    resp = client.request("tools/call", {"name": "tool_does_not_exist", "arguments": {}})
    err = resp.get("error", {})
    require(err.get("code") == -32602, f"unknown tool did not return -32602: {resp}")

    # Known tool called with bad shellId should surface `isError` and not crash.
    _tool_call_expect_is_error(client, "shell_execute", {"shellId": "invalid_shell", "command": "echo hi"}, "Shell not found")
    _tool_call_expect_is_error(client, "shell_close", {"shellId": "invalid_shell"}, "Shell not found")

    # resources/read unknown URI should use the MCP resource-not-found code.
    resp = client.request("resources/read", {"uri": "shell://does-not-exist"})
    err = resp.get("error", {})
    require(err.get("code") == -32602, f"resources/read unknown uri did not return -32602: {resp}")


def _test_cursor_edge_cases(client: BaseClient) -> None:
    """Validate list methods reject invalid cursors and handle out-of-range cursors."""
    _stage("TEST: cursor edge cases")

    def _invalid_cursor_ok(method: str) -> None:
        # Clients must use opaque server cursors. Both a non-numeric value and a
        # raw integer are malformed.
        resp = client.request(method, {"cursor": "not-an-int"})
        _require_rpc_error(resp, -32602)
        resp2 = client.request(method, {"cursor": "999999"})
        _require_rpc_error(resp2, -32602)

    _invalid_cursor_ok("tools/list")
    _invalid_cursor_ok("prompts/list")
    _invalid_cursor_ok("resources/templates/list")

    # Out-of-range opaque cursor should produce an empty list result.
    tools_oo = client.request("tools/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("tools", [])
    require(isinstance(tools_oo, list) and len(tools_oo) == 0, f"tools/list out-of-range cursor should be empty: {tools_oo}")

    prompts_oo = client.request("prompts/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("prompts", [])
    require(isinstance(prompts_oo, list) and len(prompts_oo) == 0, f"prompts/list out-of-range cursor should be empty: {prompts_oo}")

    templates_oo = client.request("resources/templates/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("resourceTemplates", [])
    require(isinstance(templates_oo, list) and len(templates_oo) == 0, f"resources/templates/list out-of-range cursor should be empty: {templates_oo}")

    # resources/list needs a shell + cwd. Also validate cursor invalid/out-of-range.
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")
    with tempfile.TemporaryDirectory(prefix="mcp_shell_cursor_edge_") as td:
        for name in ("x.txt", "y.txt"):
            with open(os.path.join(td, name), "w", encoding="utf-8") as fp:
                fp.write(name)
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})

        bad = client.request("resources/list", {"cursor": "not-an-int"})
        _require_rpc_error(bad, -32602)

        res_oo = client.request("resources/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("resources", [])
        require(isinstance(res_oo, list) and len(res_oo) == 0, f"resources/list out-of-range cursor should be empty: {res_oo}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_shell_lifecycle_and_execute(client: BaseClient) -> str:
    """Validate create/execute/list/close workflow for a shell and return shellId."""
    _stage("TEST: shell lifecycle (create/execute/list/close)")
    # Create -> execute -> list -> close.
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(isinstance(shell_id, str) and shell_id.startswith("shell_"), f"shell_create invalid shellId: {created}")

    executed = _tool_call(client, "shell_execute", {"shellId": shell_id, "command": "echo hello"})
    out = executed.get("output", "")
    require(out == "hello\n", f"shell_execute output mismatch: {out!r}")

    listed = _tool_call(client, "shell_list", {})
    shells = listed.get("shells", [])
    require(any(s.get("id") == shell_id and s.get("active") is True for s in shells), f"shell_list did not show active shell {shell_id}: {listed}")

    closed = _tool_call(client, "shell_close", {"shellId": shell_id})
    require(closed.get("status") == "closed", f"shell_close status mismatch: {closed}")
    return shell_id


def _test_shell_execute_is_sync(client: BaseClient) -> None:
    """Validate `shell_execute` returns aggregated output and does not stream notifications."""
    _stage("TEST: shell_execute returns aggregated output")
    # shell_execute should not emit custom shell output notifications; deferred execution now uses MCP tasks.
    client.events.clear_notifications()
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    _tool_call(client, "shell_execute", {"shellId": shell_id, "command": "echo sync1; echo sync2"})
    time.sleep(0.3)
    notifs = client.events.snapshot_notifications()
    shell_out = [n for n in notifs if n.get("method") == "notifications/shell/output"]
    require(len(shell_out) == 0, f"shell_execute unexpectedly emitted notifications/shell/output: {shell_out}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resources_list_and_read(client: BaseClient) -> None:
    """Validate resources/list and resources/read expose files from each shell's cwd."""
    _stage("TEST: resources/list + resources/read")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    with tempfile.TemporaryDirectory(prefix="mcp_shell_resources_") as td:
        f1 = os.path.join(td, "test_file_1.txt")
        f2 = os.path.join(td, "test_file_2.log")
        f3 = os.path.join(td, "test_blob.bin")
        with open(f1, "w", encoding="utf-8") as fp:
            fp.write("Hello from test_file_1")
        with open(f2, "w", encoding="utf-8") as fp:
            fp.write("Log data")
        blob_bytes = bytes([0, 1, 2, 3, 250, 251, 252, 253, 254, 255])
        with open(f3, "wb") as fp:
            fp.write(blob_bytes)

        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})

        resp = client.request("resources/list", {})
        resources = resp.get("result", {}).get("resources", [])
        names = [r.get("name", "") for r in resources]
        require(any("test_file_1.txt" in n for n in names), f"resources/list missing test_file_1.txt; got={names}")
        require(any("test_file_2.log" in n for n in names), f"resources/list missing test_file_2.log; got={names}")
        require(any("test_blob.bin" in n for n in names), f"resources/list missing test_blob.bin; got={names}")

        target_uri = None
        for r in resources:
            if "test_file_1.txt" in r.get("name", ""):
                target_uri = r.get("uri")
                break
        require(target_uri, "resources/list did not include uri for test_file_1.txt")

        read_resp = client.request("resources/read", {"uri": target_uri})
        contents = read_resp.get("result", {}).get("contents", [])
        require(contents and isinstance(contents, list), f"resources/read returned no contents: {read_resp}")
        text = contents[0].get("text", "")
        require(text == "Hello from test_file_1", f"resources/read content mismatch: {text!r}")

        # Binary resources must be returned as base64 in `blob` (not `text`).
        bin_uri = None
        for r in resources:
            if "test_blob.bin" in r.get("name", ""):
                bin_uri = r.get("uri")
                break
        require(bin_uri, "resources/list did not include uri for test_blob.bin")

        read_bin = client.request("resources/read", {"uri": bin_uri})
        bin_contents = read_bin.get("result", {}).get("contents", [])
        require(bin_contents and isinstance(bin_contents, list), f"resources/read (bin) returned no contents: {read_bin}")
        item = bin_contents[0]
        require("blob" in item and isinstance(item.get("blob"), str), f"resources/read (bin) missing blob: {item}")
        require("text" not in item, f"resources/read (bin) unexpectedly included text: {item}")
        got_bytes = base64.b64decode(item["blob"].encode("utf-8"))
        require(got_bytes == blob_bytes, f"resources/read (bin) blob mismatch: {got_bytes!r} != {blob_bytes!r}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resources_read_via_template_uri(client: BaseClient) -> None:
    """Validate client-constructed URIs (from templates) can be resolved."""
    _stage("TEST: resources/read via template URI")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    with tempfile.TemporaryDirectory(prefix="mcp_shell_template_uri_") as td:
        p = os.path.join(td, "templated.txt")
        with open(p, "w", encoding="utf-8") as fp:
            fp.write("templated-contents")

        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})

        # getShellCwd() is derived from OS process state; give it a moment to reflect `cd`.
        deadline = now() + 3.0
        while True:
            listed = client.request("resources/list", {}).get("result", {}).get("resources", [])
            names = [r.get("name", "") for r in listed]
            if any("templated.txt" in n for n in names):
                break
            if now() >= deadline:
                raise TestFailure(f"resources/list never reflected cwd change to include templated.txt; got={names}")
            time.sleep(0.1)

        # Use realpath to avoid macOS /var -> /private/var symlink mismatches.
        abs_path = os.path.realpath(p)
        uri = f"shell://{shell_id}{_percent_encode_path(abs_path)}"

        read_resp = client.request("resources/read", {"uri": uri})
        contents = read_resp.get("result", {}).get("contents", [])
        require(contents and isinstance(contents, list), f"resources/read returned no contents: {read_resp}")
        require(contents[0].get("text") == "templated-contents", f"templated resources/read mismatch: {contents}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resource_read_large_file(client: BaseClient) -> None:
    """Validate resources/read returns the full contents of a large file.

    Note: the bash example routes inline progress notifications via the client
    principal (empty without auth) rather than the request's response stream, so
    `notifications/progress` is not observable from this server in the stateless
    model. We therefore assert the observable behaviour: a large file reads back
    in full. (We also avoid sending a `_meta.progressToken`, which would force an
    SSE response stream that the server keeps open without delivering anything.)
    """
    _stage("TEST: resources/read large file")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    with tempfile.TemporaryDirectory(prefix="mcp_shell_progress_") as td:
        p = os.path.join(td, "big.txt")
        payload = b"a" * (512 * 1024)
        with open(p, "wb") as fp:
            fp.write(payload)
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})

        abs_path = os.path.realpath(p)
        uri = f"shell://{shell_id}{_percent_encode_path(abs_path)}"
        read_resp = client.request("resources/read", {"uri": uri})
        contents = read_resp.get("result", {}).get("contents", [])
        require(contents and isinstance(contents, list), f"resources/read returned no contents: {read_resp}")
        text = contents[0].get("text", "")
        require(len(text) == len(payload), f"large resources/read truncated: {len(text)} != {len(payload)}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resources_read_reject_directory(client: BaseClient) -> None:
    """Validate resources/read rejects directory URIs (must be files)."""
    _stage("TEST: resources/read rejects directories")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    with tempfile.TemporaryDirectory(prefix="mcp_shell_dir_read_") as td:
        subdir = os.path.join(td, "subdir")
        os.mkdir(subdir)
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})
        abs_path = os.path.realpath(subdir)
        uri = f"shell://{shell_id}{_percent_encode_path(abs_path)}"
        resp = client.request("resources/read", {"uri": uri})
        _require_rpc_error(resp, -32602)

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_resources_list_reflects_changes(client: BaseClient) -> None:
    """Validate resources/list reflects new files created by shell commands.

    Note: the bash example emits `notifications/resources/list_changed` via the
    client principal (empty without auth) rather than a `subscriptions/listen`
    stream, so the list_changed notification is not observable from this server
    in the stateless model. We assert the observable behaviour instead: after a
    command creates a file, resources/list (recomputed per request from the
    shell cwd) includes it.
    """
    _stage("TEST: resources/list reflects filesystem changes")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    with tempfile.TemporaryDirectory(prefix="mcp_shell_list_changed_") as td:
        # Establish a known cwd for the shell.
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": f"cd {td}"})

        # Touching a file should change the set returned by resources/list.
        _tool_call(client, "shell_execute", {"shellId": shell_id, "command": "echo hi > new_file.txt"})

        deadline = now() + 8.0
        names: list[str] = []
        while now() < deadline:
            listed = client.request("resources/list", {}).get("result", {}).get("resources", [])
            names = [r.get("name", "") for r in listed]
            if any("new_file.txt" in n for n in names):
                break
            time.sleep(0.1)
        require(any("new_file.txt" in n for n in names), f"resources/list did not reflect new_file.txt: {names}")

    _tool_call(client, "shell_close", {"shellId": shell_id})


def _test_shell_execute_task(client: BaseClient) -> None:
    """Validate shell_execute can run asynchronously through MCP tasks (SEP-2663).

    Declaring the tasks extension makes the task-capable shell_execute run as a
    task (resultType:"task"); the outcome is fetched by polling tasks/get.
    """
    _stage("TEST: task-augmented shell_execute")
    # Declare the tasks extension for this client identity.
    client.configure_client({"roots": {}, "extensions": {"io.modelcontextprotocol/tasks": {}}})
    try:
        created = _tool_call(client, "shell_create", {})
        shell_id = created.get("shellId")
        require(shell_id, "shell_create returned empty shellId")

        start = now()
        task_id = _start_task(
            client,
            "shell_execute",
            {"shellId": shell_id, "command": "for i in 1 2 3; do echo line$i; sleep 0.2; done"},
        )
        require(now() - start < 1.5, "task-augmented shell_execute should return promptly")

        done = poll_task(client, task_id, timeout_s=8.0)
        require(done.get("status") == "completed", f"task shell_execute should complete: {done}")
        output = done.get("result", {}).get("structuredContent", {}).get("output", "")
        require("line1" in output and "line2" in output and "line3" in output, f"task shell_execute output missing lines: {output!r}; task={done}")

        _tool_call(client, "shell_close", {"shellId": shell_id})
    finally:
        # Restore the default (non-tasks) client identity for subsequent tests.
        client.configure_client({"roots": {}})


def _test_shell_close_idempotence(client: BaseClient) -> None:
    """Validate closing an already-closed shell reports an error (not a crash)."""
    _stage("TEST: shell_close idempotence")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")

    _tool_call(client, "shell_close", {"shellId": shell_id})
    _tool_call_expect_is_error_any(client, "shell_close", {"shellId": shell_id}, ["Shell not found", "already", "closed"])


def _test_shell_list_after_close(client: BaseClient) -> None:
    """Validate shell_list reflects closed shells as inactive/absent."""
    _stage("TEST: shell_list after close")
    created = _tool_call(client, "shell_create", {})
    shell_id = created.get("shellId")
    require(shell_id, "shell_create returned empty shellId")
    _tool_call(client, "shell_close", {"shellId": shell_id})
    listed = _tool_call(client, "shell_list", {})
    shells = listed.get("shells", [])
    match = [s for s in shells if s.get("id") == shell_id]
    if match:
        require(match[0].get("active") is False, f"shell_list should mark closed shell inactive: {match[0]}")


def _run_discovery_group(client: BaseClient) -> None:
    """Validate discovery, listings, pagination, prompts, and completion."""
    _stage("SUITE START")
    _test_discover(client)
    _test_tools_list(client)
    _test_pagination(client)
    _test_resource_templates_list(client)
    _test_prompts(client)
    _test_prompts_error_paths(client)
    _test_completion(client)


def _run_error_group(client: BaseClient) -> None:
    """Validate tool, cursor, and JSON-RPC error paths."""
    _test_discover(client)
    _test_tool_error_paths(client)
    _test_cursor_edge_cases(client)

    bad = client.request("invalid/method", {})
    err = bad.get("error", {})
    require(err.get("code") == -32601, f"invalid method did not return -32601: {bad}")


def _run_resource_group(client: BaseClient) -> None:
    """Validate dynamic Resources, templates, and file safety behavior."""
    _test_discover(client)
    _test_resources_list_and_read(client)
    _test_resources_list_reflects_changes(client)
    _test_resources_read_via_template_uri(client)
    _test_resource_read_large_file(client)
    _test_resources_read_reject_directory(client)


def _run_shell_group(client: BaseClient) -> None:
    """Validate synchronous, Task-backed, and lifecycle shell behavior."""
    _test_discover(client)
    _test_shell_execute_is_sync(client)
    _test_shell_execute_task(client)
    _test_shell_close_idempotence(client)
    _test_shell_list_after_close(client)
    _test_shell_lifecycle_and_execute(client)

    _stage("SUITE END")


FEATURE_GROUPS = {
    "discovery": _run_discovery_group,
    "errors": _run_error_group,
    "resources": _run_resource_group,
    "shell": _run_shell_group,
}


# ======================================================================
# CLI entrypoint
# ======================================================================

def main(argv: list[str]) -> int:
    """CLI entrypoint."""
    ap = argparse.ArgumentParser(
        description="Unified feature test for the bash_shell example server"
    )
    ap.add_argument("--bin", default=DEFAULT_BIN, help="Path to mcp_bash_server binary")
    ap.add_argument("--transport", choices=["all", "stdio", "http"], default="all")
    ap.add_argument("--port", type=int, default=0, help="Port for HTTP transports (0 = auto)")
    ap.add_argument("--verbose", action="store_true", help="Print verbose per-stage output")
    args = ap.parse_args(argv)

    global _VERBOSE
    _VERBOSE = bool(args.verbose)

    server_bin = os.path.abspath(args.bin)
    if not os.path.exists(server_bin):
        print(f"ERROR: server binary not found: {server_bin}", file=sys.stderr)
        return 2

    failures: list[str] = []

    def run_one(name: str, make_client):
        """Run a single transport variant and record failures."""
        try:
            _stage(f"RUN: {name}")
            c = make_client()
            try:
                for group in FEATURE_GROUPS.values():
                    group(c)
            finally:
                c.close()
            print(f"PASS: {name}")
        except Exception as e:
            failures.append(f"{name}: {e}")
            print(f"FAIL: {name}: {e}", file=sys.stderr)

    if args.transport in ("all", "stdio"):
        run_one("stdio", lambda: StdioClient(server_bin))

    if args.transport in ("all", "http"):
        port = args.port if args.port else pick_free_port()
        run_one(f"http:{port}", lambda: HttpClient(server_bin, port))

    if failures:
        print("\nFailures:", file=sys.stderr)
        for f in failures:
            print(f"- {f}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))


# ======================================================================
# Pytest entrypoints (so `pytest` actually exercises this suite)
# ======================================================================


def _pytest_server_bin() -> str:
    server_bin = os.path.abspath(os.environ.get("MCP_BASH_SERVER_BIN", DEFAULT_BIN))
    if not os.path.exists(server_bin):
        pytest.skip(f"mcp_bash_server binary not found: {server_bin}")
    return server_bin


@pytest.mark.parametrize("transport", ("stdio", "http"))
@pytest.mark.parametrize("group_name", tuple(FEATURE_GROUPS))
def test_bash_shell_features(transport: str, group_name: str) -> None:
    server_bin = _pytest_server_bin()
    client = (
        StdioClient(server_bin)
        if transport == "stdio"
        else HttpClient(server_bin, pick_free_port())
    )
    try:
        FEATURE_GROUPS[group_name](client)
    finally:
        client.close()
