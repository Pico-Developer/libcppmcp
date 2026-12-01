# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""MCP test client classes (stdio and HTTP transports).

`BaseClient` defines the request/notification interface the test suites use;
`StdioClient` launches the server as a child process and frames newline-
delimited JSON on stdin/stdout, while `HttpClient` drives Streamable HTTP with
SSE. Both inject the required per-request `_meta` so tests speak the stateless
2026-07-28 protocol without repeating envelope boilerplate.
"""

import collections
import http.client
import json
import os
import socket
import subprocess
import threading
import time

from .assertions import TestFailure, require
from .constants import (
    META_CLIENT_CAPABILITIES,
    META_CLIENT_INFO,
    META_PROTOCOL_VERSION,
    PROTOCOL_VERSION,
)
from .utils import _routing_name_for, now, routing_header_value


class _EventStore:
    """Thread-safe store for JSON-RPC responses and notifications."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._cv = threading.Condition(self._lock)
        self._responses_by_id: dict[str, dict] = {}
        self._notifications: list[dict] = []

    def add_server_request(self, msg: dict) -> None:
        with self._cv:
            self._notifications.append(msg)
            self._cv.notify_all()

    def add_message(self, msg: object) -> None:
        with self._cv:
            if isinstance(msg, list):
                for it in msg:
                    if isinstance(it, dict):
                        if ("id" in it) and ("jsonrpc" in it):
                            self._responses_by_id[str(it["id"])] = it
                        elif ("method" in it) and ("jsonrpc" in it):
                            self._notifications.append(it)
                self._cv.notify_all()
                return
            if isinstance(msg, dict) and ("id" in msg) and ("jsonrpc" in msg):
                self._responses_by_id[str(msg["id"])] = msg
            elif isinstance(msg, dict) and ("method" in msg) and ("jsonrpc" in msg):
                self._notifications.append(msg)
            self._cv.notify_all()

    def clear_notifications(self) -> None:
        with self._cv:
            self._notifications.clear()
            self._cv.notify_all()

    def clear_response(self, req_id: str) -> None:
        with self._cv:
            self._responses_by_id.pop(str(req_id), None)
            self._cv.notify_all()

    def snapshot_notifications(self) -> list[dict]:
        with self._cv:
            return list(self._notifications)

    def wait_response(self, req_id: str, timeout_s: float) -> dict:
        deadline = now() + timeout_s
        with self._cv:
            while now() < deadline:
                if req_id in self._responses_by_id:
                    return self._responses_by_id[req_id]
                remaining = deadline - now()
                if remaining <= 0:
                    break
                self._cv.wait(timeout=remaining)
        raise TestFailure(f"Timed out waiting for response id={req_id}")

    def wait_notification(self, method: str, timeout_s: float, predicate=None) -> dict:
        deadline = now() + timeout_s
        with self._cv:
            while now() < deadline:
                for n in self._notifications:
                    if n.get("method") == method and (predicate is None or predicate(n)):
                        return n
                remaining = deadline - now()
                if remaining <= 0:
                    break
                self._cv.wait(timeout=remaining)
        raise TestFailure(f"Timed out waiting for notification method={method}")


class BaseClient:
    """Abstract base MCP test client.

    Provides request/notify/wait patterns with per-request `_meta` injection
    (SEP-2575). Subclasses implement transport-specific send/wait/close.
    """

    def __init__(self) -> None:
        self.events = _EventStore()
        self._next_id = 1
        self._client_info = {"name": "testMcpServer-tests", "version": "1.0"}
        self._client_capabilities: dict = {}

    def configure_client(self, capabilities: dict, client_info: dict | None = None) -> None:
        self._client_capabilities = dict(capabilities or {})
        if client_info:
            self._client_info = dict(client_info)

    def _inject_meta(self, method: str, params: dict) -> dict:
        params = dict(params or {})
        meta = dict(params.get("_meta") or {})
        meta[META_PROTOCOL_VERSION] = PROTOCOL_VERSION
        meta[META_CLIENT_INFO] = self._client_info
        meta[META_CLIENT_CAPABILITIES] = self._client_capabilities
        params["_meta"] = meta
        return params

    def _send(self, payload: object) -> None:
        raise NotImplementedError

    def _wait_response(self, req_id: str, timeout_s: float) -> dict:
        raise NotImplementedError

    def request_with_id(self, req_id: str, method: str, params: dict, timeout_s: float = 8.0) -> dict:
        payload = {"jsonrpc": "2.0", "id": req_id, "method": method, "params": self._inject_meta(method, params)}
        self._send(payload)
        return self._wait_response(str(req_id), timeout_s=timeout_s)

    def request(self, method: str, params: dict, timeout_s: float = 8.0) -> dict:
        req_id = str(self._next_id)
        self._next_id += 1
        return self.request_with_id(req_id, method, params, timeout_s=timeout_s)

    def notify(self, method: str, params: dict) -> None:
        payload = {"jsonrpc": "2.0", "method": method, "params": self._inject_meta(method, params)}
        self._send(payload)

    def wait_notification(self, method: str, timeout_s: float, predicate=None) -> dict:
        return self.events.wait_notification(method, timeout_s=timeout_s, predicate=predicate)

    def close(self) -> None:
        raise NotImplementedError


class StdioClient(BaseClient):
    """MCP client over stdio transport (JSON-RPC on stdin/stdout lines)."""

    def __init__(self, server_bin: str, env_extra: dict[str, str] | None = None) -> None:
        super().__init__()
        self._stderr_tail: collections.deque[str] = collections.deque(maxlen=200)
        env = os.environ.copy()
        if env_extra:
            env.update(env_extra)
        self._proc = subprocess.Popen(
            [server_bin, "--stdio"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=env,
        )
        require(
            self._proc.stdin is not None and self._proc.stdout is not None and self._proc.stderr is not None,
            "Failed to start stdio server",
        )
        self._stderr_thread = threading.Thread(target=self._drain_stderr, daemon=True)
        self._stderr_thread.start()
        self._stdout_thread = threading.Thread(target=self._read_stdout, daemon=True)
        self._stdout_thread.start()

    def _drain_stderr(self) -> None:
        try:
            assert self._proc.stderr is not None
            for line in self._proc.stderr:
                self._stderr_tail.append(line.rstrip("\n"))
        except Exception:
            return

    def _read_stdout(self) -> None:
        assert self._proc.stdout is not None
        for line in self._proc.stdout:
            line = line.strip()
            if not line:
                continue
            try:
                msg = json.loads(line)
            except Exception:
                continue

            if isinstance(msg, dict) and ("method" in msg) and ("id" in msg):
                self.events.add_server_request(msg)
                continue

            self.events.add_message(msg)

    def _send(self, payload: object) -> None:
        assert self._proc.stdin is not None
        self._proc.stdin.write(json.dumps(payload) + "\n")
        self._proc.stdin.flush()

    def _wait_response(self, req_id: str, timeout_s: float) -> dict:
        return self.events.wait_response(req_id, timeout_s=timeout_s)

    def close(self) -> None:
        if self._proc.poll() is None:
            try:
                self._proc.terminate()
                self._proc.wait(timeout=2.0)
            except Exception:
                try:
                    self._proc.kill()
                except Exception:
                    pass


class HttpClient(BaseClient):
    """MCP client over HTTP transport (POST requests + SSE notifications)."""

    def __init__(
        self,
        server_bin: str,
        port: int,
        env_extra: dict[str, str] | None = None,
        extra_headers: dict[str, str] | None = None,
    ) -> None:
        super().__init__()
        self._port = port
        self._stderr_tail: collections.deque[str] = collections.deque(maxlen=200)
        self._extra_headers = dict(extra_headers or {})

        env = os.environ.copy()
        if env_extra:
            env.update(env_extra)
        self._proc = subprocess.Popen(
            [server_bin, "--http", "--port", str(port)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=env,
        )
        require(self._proc.stderr is not None, "Failed to start http server")
        self._stderr_thread = threading.Thread(target=self._drain_stderr, daemon=True)
        self._stderr_thread.start()
        self._wait_listening(timeout_s=3.0)

    def _drain_stderr(self) -> None:
        try:
            assert self._proc.stderr is not None
            for line in self._proc.stderr:
                try:
                    self._stderr_tail.append(line.rstrip("\n"))
                except Exception:
                    pass
        except Exception:
            return

    def _wait_listening(self, timeout_s: float) -> None:
        deadline = now() + timeout_s
        last_err = None
        while now() < deadline:
            try:
                s = socket.create_connection(("127.0.0.1", self._port), timeout=0.5)
                s.close()
                return
            except Exception as e:
                last_err = e
                time.sleep(0.05)
        raise TestFailure(f"HTTP server did not become reachable on 127.0.0.1:{self._port}: {last_err}")

    def _consume_sse_body(self, fileobj) -> None:
        event_type = None
        data_lines: list[str] = []
        while True:
            try:
                raw = fileobj.readline()
                if not raw:
                    return
                line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
            except Exception:
                return
            if line.startswith("event:"):
                event_type = line.split(":", 1)[1].strip()
                continue
            if line.startswith("id:"):
                continue
            if line.startswith("data:"):
                data_lines.append(line.split(":", 1)[1].lstrip())
                continue
            if line == "":
                if (event_type in (None, "message")) and data_lines:
                    data = "\n".join(data_lines)
                    try:
                        self.events.add_message(json.loads(data))
                    except Exception:
                        pass
                event_type = None
                data_lines = []

    def _http_post(self, payload: object, *, timeout_s: float = 5.0) -> tuple[int, dict[str, str], str]:
        body = json.dumps(payload).encode("utf-8")
        headers = {
            "Content-Type": "application/json",
            "Accept": "application/json, text/event-stream",
        }
        if isinstance(payload, dict) and payload.get("method"):
            headers["Mcp-Method"] = routing_header_value(payload["method"])
            params = payload.get("params")
            meta = params.get("_meta") if isinstance(params, dict) else None
            protocol_version = (
                meta.get(META_PROTOCOL_VERSION)
                if isinstance(meta, dict)
                else None
            )
            headers["MCP-Protocol-Version"] = (
                protocol_version
                if isinstance(protocol_version, str) and protocol_version
                else PROTOCOL_VERSION
            )
            routing_name = _routing_name_for(payload)
            if routing_name is not None:
                headers["Mcp-Name"] = routing_header_value(routing_name)
        headers.update(self._extra_headers)
        conn = http.client.HTTPConnection("127.0.0.1", self._port, timeout=timeout_s)
        try:
            conn.request("POST", "/", body=body, headers=headers)
            resp = conn.getresponse()
            resp_headers = {k.lower(): v for (k, v) in resp.getheaders()}
            content_type = resp_headers.get("content-type", "")
            if "text/event-stream" in content_type:
                self._consume_sse_body(resp)
                return resp.status, resp_headers, ""
            resp_body = resp.read().decode("utf-8", errors="replace")
            return resp.status, resp_headers, resp_body
        finally:
            try:
                conn.close()
            except Exception:
                pass

    def open_raw_listen_stream(self, params: dict) -> tuple[str, threading.Thread]:
        """Send subscriptions/listen params asynchronously and return its id."""
        request_id = str(self._next_id)
        payload = {
            "jsonrpc": "2.0",
            "id": request_id,
            "method": "subscriptions/listen",
            "params": self._inject_meta("subscriptions/listen", params),
        }
        self._next_id += 1

        def _run() -> None:
            try:
                _status, _headers, body = self._http_post(
                    payload, timeout_s=30.0
                )
                if body.strip():
                    self.events.add_message(json.loads(body))
            except Exception:
                pass

        t = threading.Thread(target=_run, daemon=True)
        t.start()
        return request_id, t

    def open_listen_stream(self, notification_filter: dict) -> threading.Thread:
        """Open a spec-shaped subscriptions/listen SSE stream."""
        _request_id, thread = self.open_raw_listen_stream(
            {"notifications": dict(notification_filter)}
        )
        return thread

    def _send(self, payload: object) -> None:
        _status, _headers, body = self._http_post(payload, timeout_s=8.0)
        if body.strip():
            self.events.add_message(json.loads(body))

    def raw_request(self, method: str, params: dict, timeout_s: float = 8.0):
        """POST a request and return the raw (status, headers, body) tuple.

        Unlike request(), this does not wait on the async response registry, so
        callers can assert on the HTTP status line (e.g. SEP-2243 status mapping).
        """
        payload = {
            "jsonrpc": "2.0",
            "id": str(self._next_id),
            "method": method,
            "params": self._inject_meta(method, params),
        }
        self._next_id += 1
        return self._http_post(payload, timeout_s=timeout_s)

    def _wait_response(self, req_id: str, timeout_s: float) -> dict:
        return self.events.wait_response(req_id, timeout_s=timeout_s)

    @property
    def port(self) -> int:
        return self._port

    def close(self) -> None:
        try:
            conn = http.client.HTTPConnection("127.0.0.1", self._port, timeout=1)
            try:
                conn.request(
                    "POST",
                    "/shutdown",
                    body=b"{}",
                    headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
                )
                conn.getresponse().read()
            finally:
                conn.close()
        except Exception:
            pass
        if self._proc.poll() is None:
            try:
                self._proc.terminate()
                self._proc.wait(timeout=2.0)
            except Exception:
                try:
                    self._proc.kill()
                except Exception:
                    pass
