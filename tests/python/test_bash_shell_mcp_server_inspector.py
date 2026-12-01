#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Inspector-based integration test for the `examples/bash_shell/server` server.

This script uses an already-resolved official MCP Inspector executable as the
test driver when the installed package can complete stateless MCP 2026-07-28
CLI requests. `test.sh` locates the executable and asks for consent before any
download. The complete non-Inspector pytest suite covers the canonical
protocol behavior; this file is an external-toolchain smoke test.

Notes:
- The Inspector CLI smoke path intentionally exercises a subset of MCP methods:
  tools/list, tools/call, resources/list, resources/read, prompts/list, prompts/get.
- This test does not attempt to automate the Inspector web UI.
"""

from __future__ import annotations

import argparse
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

import pytest

from _harness import TestFailure, native_binary, pick_free_port, require
from scripts import inspector_tools, inspector_webui_runner

pytestmark = pytest.mark.inspector


def _default_server_bin() -> str:
    """Return the packaged `mcp_bash_server` binary from out/."""

    return str(native_binary("mcp_bash_server"))


DEFAULT_BIN = _default_server_bin()


_VERBOSE = False


def _inspector_bin() -> str:
    """Return the Inspector executable resolved by `test.sh`."""

    configured = os.environ.get("MCP_INSPECTOR_BIN")
    if not configured:
        raise TestFailure(
            "MCP_INSPECTOR_BIN is unset; run Inspector tests through "
            "./test.sh --mode inspector"
        )
    return configured


def _vlog(msg: str) -> None:
    """Print a verbose log line when `--verbose` is enabled."""
    if _VERBOSE:
        print(msg, flush=True)


def _stage(title: str) -> None:
    """Print a visible stage header when `--verbose` is enabled."""
    if _VERBOSE:
        print("\n" + "=" * 70, flush=True)
        print(title, flush=True)
        print("=" * 70, flush=True)


def _wait_tcp_listen(port: int, timeout_s: float = 3.0) -> None:
    """Wait until a TCP server is listening on 127.0.0.1:`port`."""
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
    raise TestFailure(f"Server did not start listening on 127.0.0.1:{port}: {last_err}")


def _run_inspector_cli(args: list[str], timeout_s: float = 60.0) -> dict:
    """Run MCP Inspector in CLI mode and return parsed JSON output."""
    cmd = [
        _inspector_bin(),
        "--cli",
        *args,
        "--format",
        "json",
    ]
    _vlog("[inspector] " + " ".join(cmd))
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=timeout_s)
    except subprocess.TimeoutExpired as e:
        raise TestFailure(
            "Inspector CLI did not complete an MCP 2026-07-28 request "
            f"within {timeout_s:.0f}s: {' '.join(cmd)}; stdout={e.stdout!r}; stderr={e.stderr!r}"
        ) from e
    if p.returncode != 0:
        raise TestFailure(f"Inspector CLI failed (exit {p.returncode}).\nSTDERR:\n{p.stderr}\nSTDOUT:\n{p.stdout}")
    out = p.stdout.strip()
    if _VERBOSE:
        _vlog(f"[inspector] stdout bytes={len(p.stdout)}")
    try:
        response = json.loads(out) if out else {}
    except Exception as e:
        raise TestFailure(f"Inspector CLI output was not JSON: {e}; stdout={out!r}")
    require(isinstance(response, dict), f"Inspector CLI output must be an object: {response!r}")
    result = response.get("result")
    require(isinstance(result, dict), f"Inspector CLI output missing result object: {response!r}")
    return result


def _parse_tool_call_content(resp: dict) -> dict:
    """`tools/call` returns {content:[{text:"{...}"}]} where text is JSON string."""
    content = resp.get("content", [])
    require(isinstance(content, list) and content, f"tools/call missing content: {resp}")
    text = content[0].get("text", "")
    require(isinstance(text, str) and text, f"tools/call content[0].text missing: {resp}")
    try:
        return json.loads(text)
    except Exception:
        # Some error paths return a plain string in `text`.
        return {"_rawText": text}


def _assert_tools_present(tools_list_resp: dict) -> None:
    """Validate that required bash shell tools are present in tools/list output."""
    tools = tools_list_resp.get("tools", [])
    names = {t.get("name") for t in tools}
    expected = {"shell_create", "shell_execute", "shell_close", "shell_list"}
    missing = sorted(expected - names)
    require(not missing, f"tools/list missing: {missing}; got={sorted(names)}")


def _assert_prompts_present(prompts_list_resp: dict) -> None:
    """Validate that required prompts are present in prompts/list output."""
    prompts = prompts_list_resp.get("prompts", [])
    names = {p.get("name") for p in prompts}
    expected = {"analyze_output", "system_info_script", "shell_usage_guide", "shell_resources_guide", "shell_prompt_template"}
    missing = sorted(expected - names)
    require(not missing, f"prompts/list missing: {missing}; got={sorted(names)}")


def _pytest_server_bin() -> str:
    server_bin = os.path.abspath(os.environ.get("MCP_BASH_SERVER_BIN", DEFAULT_BIN))
    if not os.path.exists(server_bin):
        raise TestFailure(f"mcp_bash_server binary not found: {server_bin}")
    inspector_bin = _inspector_bin()
    if not os.path.isfile(inspector_bin):
        raise TestFailure(f"MCP Inspector executable not found: {inspector_bin}")
    return server_bin


def test_inspector_stdio_smoke() -> None:
    """Runs the Inspector CLI smoke suite (stdio)."""
    global _VERBOSE
    _VERBOSE = False
    _run_suite_stdio(_pytest_server_bin())


def test_inspector_http_smoke() -> None:
    """Runs the Inspector CLI suite (http) against a live server."""
    global _VERBOSE
    _VERBOSE = False
    port = pick_free_port()
    _run_suite_http(_pytest_server_bin(), port, server_transport_flag="--http")


def test_inspector_web_ui_modern_stdio_configuration() -> None:
    """Boot Inspector Web with the generated modern stdio server entry."""

    server_bin = _pytest_server_bin()
    inspector_bin = _inspector_bin()
    client_port = pick_free_port()
    sandbox_port = pick_free_port()
    while sandbox_port == client_port:
        sandbox_port = pick_free_port()
    token = "cppmcp-inspector-web-smoke"

    with tempfile.TemporaryDirectory(
        prefix="cppmcp-inspector-web-"
    ) as temp_dir:
        config_path = Path(temp_dir) / "mcp.json"
        inspector_tools.write_stdio_config(
            config_path,
            server_bin,
            ["--stdio"],
        )
        process, _log = inspector_webui_runner._launch_inspector_for_stdio(
            inspector_bin,
            server_bin,
            str(config_path),
            client_port=client_port,
            sandbox_port=sandbox_port,
            token=token,
        )
        try:
            inspector_webui_runner._wait_tcp_listen(
                client_port,
                timeout_s=30.0,
            )
            inspector_webui_runner._wait_tcp_listen(
                sandbox_port,
                timeout_s=30.0,
            )

            headers = {
                "Origin": (
                    f"http://{inspector_webui_runner.INSPECTOR_HOST}:"
                    f"{client_port}"
                ),
                "x-mcp-remote-auth": f"Bearer {token}",
            }
            page_request = urllib.request.Request(
                (
                    f"http://{inspector_webui_runner.INSPECTOR_HOST}:"
                    f"{client_port}/"
                ),
                headers=headers,
            )
            with urllib.request.urlopen(
                page_request,
                timeout=5.0,
            ) as page_response:
                page = page_response.read()
                require(
                    page_response.status == 200 and b"<html" in page.lower(),
                    "Inspector Web did not serve its browser page",
                )

            servers_request = urllib.request.Request(
                (
                    f"http://{inspector_webui_runner.INSPECTOR_HOST}:"
                    f"{client_port}/api/servers"
                ),
                headers=headers,
            )
            with urllib.request.urlopen(
                servers_request,
                timeout=5.0,
            ) as servers_response:
                catalog = json.loads(servers_response.read())
            server = catalog.get("mcpServers", {}).get(
                inspector_tools.SERVER_NAME
            )
            require(
                server
                == {
                    "type": "stdio",
                    "command": server_bin,
                    "args": ["--stdio"],
                    "protocolEra": "modern",
                },
                f"Inspector Web received the wrong server config: {catalog}",
            )
        finally:
            inspector_webui_runner._terminate_process(
                process,
                "inspector",
            )


def _run_suite_stdio(server_bin: str) -> None:
    """Run the Inspector CLI suite against the server in stdio mode."""
    _stage("SUITE: inspector stdio")
    # Inspector starts a fresh stdio server for each invocation, so this suite
    # exercises stateless operations and one independent shell creation.
    with tempfile.TemporaryDirectory(prefix="cppmcp-inspector-stdio-") as temp_dir:
        config_path = Path(temp_dir) / "mcp.json"
        inspector_tools.write_stdio_config(config_path, server_bin, ["--stdio"])
        common = [
            "--config",
            str(config_path),
            "--server",
            inspector_tools.SERVER_NAME,
        ]

        _stage("TEST: tools/list (stdio)")
        tools = _run_inspector_cli([*common, "--method", "tools/list"])
        _assert_tools_present(tools)

        _stage("TEST: prompts/list (stdio)")
        prompts = _run_inspector_cli([*common, "--method", "prompts/list"])
        _assert_prompts_present(prompts)

        _stage("TEST: tools/call shell_create (stdio)")
        created = _run_inspector_cli(
            [
                *common,
                "--method",
                "tools/call",
                "--tool-name",
                "shell_create",
            ]
        )
        shell_id = _parse_tool_call_content(created).get("shellId")
        require(
            isinstance(shell_id, str) and shell_id.startswith("shell_"),
            f"shell_create invalid shellId: {created}",
        )


def _run_suite_http(server_bin: str, port: int, *, server_transport_flag: str) -> None:
    """Run the Inspector CLI suite against the server in HTTP mode."""
    _stage(f"SUITE: inspector http ({server_transport_flag}, port={port})")
    base_url = f"http://127.0.0.1:{port}/"
    server = subprocess.Popen(
        [server_bin, server_transport_flag, "--port", str(port)],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        text=True,
    )
    try:
        _wait_tcp_listen(port, timeout_s=3.0)
        with tempfile.TemporaryDirectory(prefix="cppmcp-inspector-http-") as temp_dir:
            config_path = Path(temp_dir) / "mcp.json"
            inspector_tools.write_http_config(config_path, base_url)
            common = [
                "--config",
                str(config_path),
                "--server",
                inspector_tools.SERVER_NAME,
            ]

            _stage("TEST: tools/list (http)")
            tools = _run_inspector_cli([*common, "--method", "tools/list"])
            _assert_tools_present(tools)

            _stage("TEST: prompts/list (http)")
            prompts = _run_inspector_cli([*common, "--method", "prompts/list"])
            _assert_prompts_present(prompts)

            _stage("TEST: tools/call shell_create (http)")
            created = _run_inspector_cli(
                [
                    *common,
                    "--method",
                    "tools/call",
                    "--tool-name",
                    "shell_create",
                ]
            )
            shell_id = _parse_tool_call_content(created).get("shellId")
            require(
                isinstance(shell_id, str) and shell_id.startswith("shell_"),
                f"shell_create invalid shellId: {created}",
            )

    finally:
        # Ask the server to stop if possible.
        try:
            req = urllib.request.Request(
                base_url + "shutdown",
                data=b"{}",
                # Keep helper shutdown requests compliant with the stricter POST Accept validation.
                headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
            )
            urllib.request.urlopen(req, timeout=1).read()
        except Exception:
            pass

        if server.poll() is None:
            server.terminate()
            try:
                server.wait(timeout=2.0)
            except Exception:
                server.kill()


def main(argv: list[str]) -> int:
    """CLI entrypoint."""
    ap = argparse.ArgumentParser(
        description="Inspector CLI integration tests for the bash_shell example"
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

    try:
        if args.transport in ("all", "stdio"):
            _run_suite_stdio(server_bin)
            print("PASS: inspector-stdio")

        if args.transport in ("all", "http"):
            port = args.port if args.port else pick_free_port()
            _run_suite_http(server_bin, port, server_transport_flag="--http")
            print(f"PASS: inspector-http:{port}")
    except Exception as e:
        print(f"FAIL: {e}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
