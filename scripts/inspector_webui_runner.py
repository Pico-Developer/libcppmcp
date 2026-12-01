#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Guided manual test using the MCP Inspector *Web UI*.

This script launches:
- the `examples/bash_shell/server` server (either via stdio or HTTP)
- an already-resolved official MCP Inspector executable

Then it walks a human tester through the Web UI steps and collects pass/fail
answers + notes.

Why a guided script?
- The Inspector UI is interactive; automating browser actions isn't the goal here.
- This ensures consistent, repeatable manual verification for demos / QA.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
from pathlib import Path

try:
    from scripts import inspector_tools
except ModuleNotFoundError:
    import inspector_tools


def _default_server_bin() -> str:
    """Return the packaged `mcp_bash_server` binary from out/."""

    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    return os.path.join(repo_root, "out", "bin", "mcp_bash_server")


DEFAULT_BIN = _default_server_bin()


_VERBOSE = False
INSPECTOR_HOST = "127.0.0.1"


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


class TestFailure(RuntimeError):
    pass


def _require(cond: bool, msg: str) -> None:
    """Raise `TestFailure` with `msg` if `cond` is falsy."""
    if not cond:
        raise TestFailure(msg)


def _pick_free_port() -> int:
    """Return an ephemeral TCP port bound on 127.0.0.1."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return int(port)


def _port_is_free(port: int) -> bool:
    """Best-effort check that works for both IPv4 + IPv6 loopback.

    On macOS in particular, an existing listener might be bound only on IPv6 (::1)
    which won't be caught by binding 127.0.0.1. The Inspector uses "localhost",
    so we treat the port as free only if we can bind both loopbacks.
    """

    def _can_bind(family: int, host: str) -> bool:
        """Return True if we can bind `host:port` for the given address family."""
        s = None
        try:
            s = socket.socket(family, socket.SOCK_STREAM)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            if family == socket.AF_INET6:
                try:
                    s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
                except Exception:
                    pass
            s.bind((host, port))
            return True
        except Exception:
            return False
        finally:
            try:
                if s is not None:
                    s.close()
            except Exception:
                pass

    if not _can_bind(socket.AF_INET, "127.0.0.1"):
        return False
    # If IPv6 is unavailable, don't fail the check.
    try:
        return _can_bind(socket.AF_INET6, "::1")
    except Exception:
        return True


def _pick_free_port_near(preferred: int) -> int:
    """Prefer a stable port when available; otherwise fall back to any free port."""
    if _port_is_free(preferred):
        return preferred
    return _pick_free_port()


def _launch_inspector_stdio_with_retry(
    inspector_bin: str,
    server_bin: str,
    config_path: str,
    max_attempts: int = 6,
) -> tuple[subprocess.Popen, "_ProcLog", int, int, str, str]:
    """Launch Inspector for stdio, retrying on port collisions."""
    last_log: "_ProcLog | None" = None
    for attempt in range(1, max_attempts + 1):
        client_port = _pick_free_port_near(6274)
        sandbox_port = _pick_free_port_near(6277)
        if sandbox_port == client_port:
            sandbox_port = _pick_free_port()
        token = _make_token(
            f"mcp-inspector-webui-stdio-{client_port}-{sandbox_port}-{attempt}"
        )
        inspector_ui_url = (
            f"http://{INSPECTOR_HOST}:{client_port}/?"
            f"MCP_INSPECTOR_API_TOKEN={token}"
        )

        inspector_proc, log = _launch_inspector_for_stdio(
            inspector_bin,
            server_bin,
            config_path,
            client_port=client_port,
            sandbox_port=sandbox_port,
            token=token,
        )
        ports_ready = False
        try:
            _wait_tcp_listen(sandbox_port, timeout_s=20.0)
            _wait_tcp_listen(client_port, timeout_s=20.0)
            ports_ready = True
        except Exception:
            # Give log parsing a chance to capture the common error.
            try:
                _wait_for_inspector_ready(log, timeout_s=3.0)
            except Exception:
                pass

        if (
            ports_ready
            and not log.port_in_use_url
            and inspector_proc.poll() is None
        ):
            return (
                inspector_proc,
                log,
                client_port,
                sandbox_port,
                token,
                inspector_ui_url,
            )

        last_log = log
        _vlog(f"[inspector] failed to start (attempt {attempt}/{max_attempts}), retrying; port_in_use={bool(log.port_in_use_url)}")
        _terminate_process(inspector_proc, "inspector")

    raise TestFailure(f"Inspector failed to start after {max_attempts} attempts due to port collisions. Last error: {last_log.port_in_use_url if last_log else 'unknown'}")


def _launch_inspector_http_with_retry(
    inspector_bin: str,
    server_url: str,
    config_path: str,
    max_attempts: int = 6,
) -> tuple[subprocess.Popen, "_ProcLog", int, int, str, str]:
    """Launch Inspector for HTTP, retrying on port collisions."""
    last_log: "_ProcLog | None" = None
    for attempt in range(1, max_attempts + 1):
        client_port = _pick_free_port_near(6274)
        sandbox_port = _pick_free_port_near(6277)
        if sandbox_port == client_port:
            sandbox_port = _pick_free_port()
        token = _make_token(
            f"mcp-inspector-webui-http-{client_port}-{sandbox_port}-{attempt}"
        )
        inspector_ui_url = (
            f"http://{INSPECTOR_HOST}:{client_port}/?"
            f"MCP_INSPECTOR_API_TOKEN={token}"
        )

        inspector_proc, log = _launch_inspector_for_http(
            inspector_bin,
            server_url,
            config_path,
            client_port=client_port,
            sandbox_port=sandbox_port,
            token=token,
        )
        ports_ready = False
        try:
            _wait_tcp_listen(sandbox_port, timeout_s=20.0)
            _wait_tcp_listen(client_port, timeout_s=20.0)
            ports_ready = True
        except Exception:
            try:
                _wait_for_inspector_ready(log, timeout_s=3.0)
            except Exception:
                pass

        if (
            ports_ready
            and not log.port_in_use_url
            and inspector_proc.poll() is None
        ):
            return (
                inspector_proc,
                log,
                client_port,
                sandbox_port,
                token,
                inspector_ui_url,
            )

        last_log = log
        _vlog(f"[inspector] failed to start (attempt {attempt}/{max_attempts}), retrying; port_in_use={bool(log.port_in_use_url)}")
        _terminate_process(inspector_proc, "inspector")

    raise TestFailure(f"Inspector failed to start after {max_attempts} attempts due to port collisions. Last error: {last_log.port_in_use_url if last_log else 'unknown'}")


def _make_token(seed: str) -> str:
    """Deterministic-ish token so it is easy to copy/paste during a run."""
    return hashlib.sha256(seed.encode("utf-8")).hexdigest()


def _wait_tcp_listen(port: int, timeout_s: float = 3.0) -> None:
    """Wait until a TCP server is listening on loopback:`port`."""
    deadline = time.time() + timeout_s
    last_err: Exception | None = None
    while time.time() < deadline:
        try:
            try:
                s = socket.create_connection(("127.0.0.1", port), timeout=0.5)
                s.close()
                return
            except Exception as e_v4:
                last_err = e_v4
                # Some processes bind only on IPv6 loopback (::1).
                try:
                    s6 = socket.create_connection(("::1", port), timeout=0.5)
                    s6.close()
                    return
                except Exception as e_v6:
                    last_err = e_v6
        except Exception as e:
            last_err = e
            time.sleep(0.05)
    raise TestFailure(f"Server did not start listening on 127.0.0.1:{port}: {last_err}")


def _ask_yes_no(prompt: str) -> bool:
    """Prompt the user for a y/n answer and return True for yes."""
    while True:
        ans = input(f"{prompt} [y/n]: ").strip().lower()
        if ans in ("y", "yes"):
            return True
        if ans in ("n", "no"):
            return False
        print("Please answer 'y' or 'n'.")


def _ask_text(prompt: str) -> str:
    """Prompt the user for a single line of text."""
    return input(f"{prompt}: ").rstrip("\n")


def _open_browser(url: str) -> bool:
    """Open `url` in the user's default browser, with a macOS fallback."""
    if not url:
        return False

    try:
        if webbrowser.open(url, new=2, autoraise=True):
            return True
    except Exception as e:
        _vlog(f"[browser] webbrowser.open failed: {e}")

    # Python's webbrowser module can fail in some non-framework macOS Python
    # installs. Fall back to the platform `open` command so the guided UI test
    # reliably opens an interactive browser window on developer machines.
    if sys.platform == "darwin" and shutil.which("open"):
        try:
            subprocess.Popen(["open", url], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return True
        except Exception as e:
            _vlog(f"[browser] macOS open fallback failed: {e}")

    return False


class _ProcLog:
    """Captures relevant lines from a long-running process."""

    def __init__(self) -> None:
        """Initialize captured fields for Inspector output parsing."""
        self._lock = threading.Lock()
        self.lines: list[str] = []
        self.session_token: str | None = None
        self.sandbox_port: int | None = None
        self.ui_url: str | None = None
        self.port_in_use_url: str | None = None
        self._expect_url_next_line = False

    def add_line(self, s: str) -> None:
        """Record a process output line and extract relevant fields."""
        s = s.rstrip("\n")
        with self._lock:
            self.lines.append(s)

            # Common Inspector outputs (best-effort parsing).
            m = re.search(r"Session token:\s*([0-9a-fA-F]+)", s)
            if m:
                self.session_token = m.group(1)

            m = re.search(r"Auth token:\s*([0-9a-fA-F]+)", s)
            if m:
                self.session_token = m.group(1)

            m = re.search(r"Sandbox \(MCP Apps\): http://localhost:(\d+)", s)
            if m:
                self.sandbox_port = int(m.group(1))

            if "MCP Inspector PORT IS IN USE" in s:
                self.port_in_use_url = "inspector-port-in-use"

            m = re.search(r"http://localhost:(\d+)", s)
            if m and ("PORT IS IN USE" in s):
                self.port_in_use_url = m.group(0)

            # Some versions print an explicit UI URL.
            if "http://localhost:" in s and ("inspector" in s.lower() or "ui" in s.lower()):
                m2 = re.search(r"http://localhost:\d+", s)
                if m2:
                    self.ui_url = m2.group(0)

            # The client prints:
            # "🚀 MCP Inspector is up and running at:" then the URL on the next line.
            if (
                "MCP Inspector is up and running at:" in s
                or "MCP Inspector Web is up and running at:" in s
            ):
                self._expect_url_next_line = True
            elif self._expect_url_next_line:
                m = re.search(r"(http://localhost:\d+\S*)", s)
                if m:
                    self.ui_url = m.group(1)
                    self._expect_url_next_line = False


def _spawn_and_tee(cmd: list[str], name: str, log: _ProcLog, env: dict | None = None) -> subprocess.Popen:
    """Start a process and tee its output to console while parsing key info."""
    _vlog(f"[spawn] {name}: {' '.join(cmd)}")
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1, env=env)
    _require(p.stdout is not None, f"Failed to capture stdout for {name}")

    def _reader() -> None:
        """Background thread that reads process stdout and updates the log."""
        assert p.stdout is not None
        for line in p.stdout:
            log.add_line(line)
            print(f"[{name}] {line.rstrip()}", flush=True)

    t = threading.Thread(target=_reader, daemon=True)
    t.start()
    return p


def _terminate_process(p: subprocess.Popen, name: str) -> None:
    """Terminate a subprocess, escalating to kill if needed."""
    if p.poll() is not None:
        return
    try:
        p.terminate()
        p.wait(timeout=2.0)
    except Exception:
        try:
            p.kill()
        except Exception:
            pass
    finally:
        if p.poll() is None:
            raise TestFailure(f"Failed to stop process: {name}")


def _launch_inspector_for_stdio(
    inspector_bin: str,
    server_bin: str,
    config_path: str,
    *,
    client_port: int,
    sandbox_port: int,
    token: str,
) -> tuple[subprocess.Popen, _ProcLog]:
    """Launch the MCP Inspector in Web UI mode for a local stdio server command."""
    log = _ProcLog()
    _stage("LAUNCH: Inspector (stdio)")

    env = {
        **os.environ,
        "HOST": INSPECTOR_HOST,
        "CLIENT_PORT": str(client_port),
        "MCP_SANDBOX_PORT": str(sandbox_port),
        "MCP_INSPECTOR_API_TOKEN": token,
        "MCP_AUTO_OPEN_ENABLED": "false",
    }

    cmd = [
        inspector_bin,
        "--web",
        "--config",
        config_path,
    ]
    p = _spawn_and_tee(cmd, name="inspector", log=log, env=env)
    return p, log


def _launch_inspector_for_http(
    inspector_bin: str,
    server_url: str,
    config_path: str,
    *,
    client_port: int,
    sandbox_port: int,
    token: str,
) -> tuple[subprocess.Popen, _ProcLog]:
    """Launch the MCP Inspector in Web UI mode for an HTTP server URL."""
    log = _ProcLog()
    _stage(f"LAUNCH: Inspector (http) url={server_url}")

    env = {
        **os.environ,
        "HOST": INSPECTOR_HOST,
        "CLIENT_PORT": str(client_port),
        "MCP_SANDBOX_PORT": str(sandbox_port),
        "MCP_INSPECTOR_API_TOKEN": token,
        "MCP_AUTO_OPEN_ENABLED": "false",
    }

    cmd = [
        inspector_bin,
        "--web",
        "--config",
        config_path,
    ]
    p = _spawn_and_tee(cmd, name="inspector", log=log, env=env)
    return p, log


def _wait_for_inspector_ready(log: _ProcLog, timeout_s: float = 6.0) -> None:
    """Wait until the inspector prints either a usable URL/token or a port-in-use error."""
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        if log.port_in_use_url:
            return
        if log.ui_url:
            return
        time.sleep(0.1)

    # Don't silently continue when Inspector fails before printing its startup
    # banner.
    tail = "\n".join(log.lines[-15:])
    raise TestFailure(f"Inspector did not become ready within {timeout_s:.1f}s. Recent output:\n{tail}")


def _manual_steps_common(temp_dir: str, test_file_path: str) -> list[tuple[str, str]]:
    """Return a list of (step_id, instruction)."""
    return [
        (
            "connect",
            "In the Inspector UI, confirm the server connects successfully (no red errors).",
        ),
        (
            "discover",
            "Run `server/discover` if the Inspector exposes it, or confirm the UI shows discovered server capabilities after connecting.",
        ),
        (
            "tools_list",
            "Go to Tools and confirm these tools are visible: shell_create, shell_execute, shell_list, shell_close.",
        ),
        (
            "shell_create",
            "Call tool `shell_create` and note the returned `shellId` (e.g. shell_1).",
        ),
        (
            "shell_execute",
            "Call tool `shell_execute` with arguments: shellId=<your shellId>, command=`echo webui_ok` and confirm output contains exactly `webui_ok`.",
        ),
        (
            "cd_temp",
            f"Call tool `shell_execute` with command `cd {temp_dir}`. This will change the shell's CWD so Resources can list files.",
        ),
        (
            "resources_list",
            "Go to Resources and confirm you can list files. You should see `inspector_webui_test.txt` (the UI may show it as `inspector_webui_test.txt (shell_#)`).",
        ),
        (
            "resources_read",
            f"Open/read the resource for `{os.path.basename(test_file_path)}` and confirm its text content equals: `Hello from Inspector Web UI`.",
        ),
        (
            "prompts",
            "Go to Prompts and confirm prompts/list works and includes: analyze_output, system_info_script, shell_usage_guide.",
        ),
        (
            "task_execute",
            "Call tool `shell_execute` with a long command (`for i in 1 2 3; do echo line$i; sleep 0.2; done`). If the server returns a task, poll `tasks/get` and confirm the completed result contains line1, line2, and line3.",
        ),
        (
            "shell_close",
            "Call tool `shell_close` with shellId=<your shellId> and confirm status is `closed`.",
        ),
    ]


def _run_guided_session(
    mode: str,
    inspector_log: _ProcLog,
    temp_dir: str,
    test_file: str,
    *,
    server_bin: str | None = None,
    server_url: str | None = None,
    inspector_ui_url: str | None = None,
    inspector_sandbox_port: int | None = None,
    inspector_token: str | None = None,
    open_browser: bool = True,
) -> int:
    """Interactively ask the tester to confirm each step."""
    print("\n============================================================")
    print(f"Inspector Web UI Manual Test: {mode}")
    print("============================================================")

    if inspector_log.port_in_use_url:
        print("\nERROR: MCP Inspector failed to start because a port is already in use.")
        print("- Close any running MCP Inspector instances and re-run.")
        print("- Or run this script again; it will pick a different CLIENT_PORT/SERVER_PORT.")
        return 1

    print("\n**Current Run Details**")
    if server_bin:
        print(f"- Server binary: `{server_bin}`")
    if server_url:
        print(f"- Server URL: `{server_url}`")

    print("\n**Open Inspector Web UI**")
    final_ui_url = inspector_ui_url or inspector_log.ui_url
    if final_ui_url:
        print(f"- URL: `{final_ui_url}`")
        if open_browser:
            if _open_browser(final_ui_url):
                print("- Opened the Inspector Web UI in your default browser.")
            else:
                print("- WARNING: Could not open your browser automatically; copy/paste the URL above.")
    else:
        print("- URL: (not detected yet; check inspector output above)")
    if inspector_log.session_token:
        print(
            f"- Inspector API token (if prompted): "
            f"`{inspector_log.session_token}`"
        )
        print("  - If the UI asks for auth, paste this token.")
    elif inspector_token:
        print(f"- Inspector API token (script-generated): `{inspector_token}`")
        print("  - If the UI asks for an API token, paste this value.")
    if inspector_log.sandbox_port:
        print(f"- MCP Apps sandbox port: `{inspector_log.sandbox_port}`")
    elif inspector_sandbox_port:
        print(
            f"- MCP Apps sandbox port (script-chosen): "
            f"`{inspector_sandbox_port}`"
        )
    if _VERBOSE:
        _vlog(f"[inspector] sandbox_port={inspector_log.sandbox_port}")

    print("\n**Web UI Configuration (Important)**")
    print(
        "- The generated read-only server configuration already pins "
        "`protocolEra` to `modern` (MCP 2026-07-28)."
    )
    print("- Select the preconfigured `cppmcp-test-server` entry and connect.")
    if mode == "http" or (server_url and server_url.startswith("http")):
        print("  - Transport: `http` (preconfigured)")
        if server_url:
            print(f"  - Server URL: `{server_url}`")
        print(
            "  - Inspector API token: use the token embedded in the UI URL, "
            "or paste the displayed token if asked"
        )
        print("  - Click `Connect` / `Start` and ensure status becomes Connected")
        print("  - MCP 2026-07-28 uses POST-only HTTP; Inspector may consume JSON or request-scoped SSE response bodies automatically")
    else:
        print("  - Transport: `stdio` (preconfigured)")
        if server_bin:
            print(f"  - Command: `{server_bin}`")
        print("  - Args: `--stdio`")
        print(
            "  - Inspector API token: use the token embedded in the UI URL, "
            "or paste the displayed token if asked"
        )
        print("  - Click `Start` / `Connect` and ensure status becomes Connected")

    print("\nTest fixtures:")
    print(f"- Temp directory: `{temp_dir}`")
    print(f"- Test file: `{test_file}`")
    print("- Expected file content: `Hello from Inspector Web UI`")

    print("\n**What This Test Covers**")
    print("- MCP discovery/stateless metadata: server/discover + per-request _meta")
    print("- Tools: list + call (shell_create, shell_execute, shell_list, shell_close) plus task-augmented shell_execute")
    print("- Resources: list + read (from the shell's current working directory)")
    print("- Prompts: list")

    results: list[tuple[str, bool, str]] = []
    for step_id, instruction in _manual_steps_common(temp_dir, test_file):
        print("\n---")
        print(f"Step `{step_id}`:")
        print(f"- {instruction}")
        ok = _ask_yes_no("Did this step succeed?")
        note = ""
        if not ok:
            note = _ask_text("Briefly describe what went wrong")
        results.append((step_id, ok, note))

        if not ok:
            print("\nSuggested next actions:")
            print("- Check the Inspector console panel for the latest error.")
            print("- Re-check the Web UI configuration panel matches this run (transport + URL/command).")
            print("- For task execution, confirm the task was created and then inspect `tasks/get`.")
            if not _ask_yes_no("Continue to the next step anyway?"):
                break

    print("\n============================================================")
    print("Manual Test Summary")
    print("============================================================")
    failed = 0
    for step_id, ok, note in results:
        if ok:
            print(f"- PASS {step_id}")
        else:
            failed += 1
            print(f"- FAIL {step_id}: {note}")

    if failed == 0:
        print("\nAll manual Inspector UI steps passed.")
        return 0
    print(f"\n{failed} step(s) failed.")
    return 1


def main(argv: list[str]) -> int:
    """CLI entrypoint."""
    ap = argparse.ArgumentParser(description="Guided manual test using MCP Inspector Web UI")
    ap.add_argument("--bin", default=DEFAULT_BIN, help="Path to mcp_bash_server binary")
    ap.add_argument(
        "--inspector-bin",
        default=os.environ.get("MCP_INSPECTOR_BIN", ""),
        help="Path to an existing mcp-inspector executable",
    )
    ap.add_argument("--transport", choices=["all", "stdio", "http"], default="all")
    ap.add_argument("--port", type=int, default=0, help="Port for HTTP transports (0 = auto)")
    ap.add_argument(
        "--no-open-browser",
        action="store_true",
        help="Do not automatically open the Inspector Web UI browser page",
    )
    ap.add_argument("--verbose", action="store_true", help="Print verbose per-stage output")
    args = ap.parse_args(argv)

    global _VERBOSE
    _VERBOSE = bool(args.verbose)

    server_bin = os.path.abspath(args.bin)
    if not os.path.exists(server_bin):
        print(f"ERROR: server binary not found: {server_bin}", file=sys.stderr)
        return 2
    inspector_bin = os.path.abspath(os.path.expanduser(args.inspector_bin))
    if (
        not args.inspector_bin
        or not os.path.isfile(inspector_bin)
        or (os.name != "nt" and not os.access(inspector_bin, os.X_OK))
    ):
        print(
            "ERROR: MCP Inspector executable not found. Run this test through "
            "./test.sh --mode inspector, or pass --inspector-bin.",
            file=sys.stderr,
        )
        return 2

    overall_rc = 0

    # Create fixtures that the tester will validate via Resources.
    _stage("SETUP: create temp fixtures")
    temp_dir = tempfile.mkdtemp(prefix="mcp_inspector_webui_")
    test_file = os.path.join(temp_dir, "inspector_webui_test.txt")
    with open(test_file, "w", encoding="utf-8") as fp:
        fp.write("Hello from Inspector Web UI")

    try:
        if args.transport in ("all", "stdio"):
            inspector_proc = None
            try:
                config_path = Path(temp_dir) / "stdio-mcp.json"
                inspector_tools.write_stdio_config(
                    config_path,
                    server_bin,
                    ["--stdio"],
                )
                inspector_proc, log, _client_port, sandbox_port, token, inspector_ui_url = _launch_inspector_stdio_with_retry(
                    inspector_bin,
                    server_bin,
                    str(config_path),
                )
                rc = _run_guided_session(
                    "stdio",
                    log,
                    temp_dir,
                    test_file,
                    server_bin=server_bin,
                    inspector_ui_url=inspector_ui_url,
                    inspector_sandbox_port=sandbox_port,
                    inspector_token=token,
                    open_browser=not args.no_open_browser,
                )
                overall_rc = max(overall_rc, rc)
                input("\nPress Enter to close Inspector (stdio) and continue...")
            finally:
                if inspector_proc is not None:
                    _terminate_process(inspector_proc, "inspector")

        if args.transport in ("all", "http"):
            port = args.port if args.port else _pick_free_port()
            server_proc = None
            inspector_proc = None
            try:
                _stage(f"LAUNCH: bash_shell server (http) port={port}")
                server_proc = subprocess.Popen(
                    [server_bin, "--http", "--port", str(port)],
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    text=True,
                )
                _wait_tcp_listen(port, timeout_s=3.0)

                server_url = f"http://127.0.0.1:{port}/mcp"
                config_path = Path(temp_dir) / "http-mcp.json"
                inspector_tools.write_http_config(config_path, server_url)
                inspector_proc, log, _client_port, sandbox_port, token, inspector_ui_url = _launch_inspector_http_with_retry(
                    inspector_bin,
                    server_url,
                    str(config_path),
                )

                rc = _run_guided_session(
                    f"http ({server_url})",
                    log,
                    temp_dir,
                    test_file,
                    server_bin=server_bin,
                    server_url=server_url,
                    inspector_ui_url=inspector_ui_url,
                    inspector_sandbox_port=sandbox_port,
                    inspector_token=token,
                    open_browser=not args.no_open_browser,
                )
                overall_rc = max(overall_rc, rc)
                input("\nPress Enter to close Inspector (http) and continue...")
            finally:
                if inspector_proc is not None:
                    _terminate_process(inspector_proc, "inspector")
                if server_proc is not None and server_proc.poll() is None:
                    try:
                        server_proc.terminate()
                        server_proc.wait(timeout=2.0)
                    except Exception:
                        try:
                            server_proc.kill()
                        except Exception:
                            pass
    finally:
        try:
            shutil.rmtree(temp_dir)
        except Exception:
            pass

    return overall_rc


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
