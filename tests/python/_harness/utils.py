# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""General-purpose test utilities."""

import socket
import time

from .assertions import TestFailure, require


def now() -> float:
    """Return current time as float seconds."""
    return time.time()


def pick_free_port() -> int:
    """Return an ephemeral TCP port available on localhost."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return int(port)


def wait_until(fn, *, timeout_s: float, sleep_s: float = 0.05, desc: str = "condition") -> None:
    """Poll fn() until it returns true or timeout_s elapses."""
    deadline = now() + timeout_s
    while now() < deadline:
        if fn():
            return
        time.sleep(sleep_s)
    raise TestFailure(f"Timed out waiting for {desc}")


def routing_header_value(value: object) -> str:
    """Encode a value for an MCP routing HTTP header.

    Values that are empty, have leading/trailing whitespace, contain control
    or non-ASCII characters, or look like they are already sentinel-encoded get
    wrapped in the SEP-2243 sentinel `=?base64?<STANDARD-base64>?=`.
    """
    import base64

    text = str(value)
    needs_encoding = text == "" or (text.startswith("=?base64?") and text.endswith("?="))
    if not needs_encoding and text[:1] in (" ", "\t") or (text and text[-1:] in (" ", "\t")):
        needs_encoding = True
    if not needs_encoding:
        for ch in text:
            code = ord(ch)
            # Control chars (incl. CR/LF) and non-ASCII require encoding;
            # interior space/tab are legal HTTP field-value characters.
            if code < 0x20 or code == 0x7F or code >= 0x80:
                needs_encoding = True
                break
    if not needs_encoding:
        return text
    # SEP-2243 sentinel uses STANDARD base64 (RFC 4648 §4), with padding.
    return "=?base64?" + base64.b64encode(text.encode("utf-8")).decode("ascii") + "?="


def _routing_name_for(payload: dict) -> str | None:
    """Derive a routing name (for Mcp-Name header) from a request payload."""
    params = payload.get("params") if isinstance(payload.get("params"), dict) else {}
    method = payload.get("method")
    if method in ("tools/call", "prompts/get") and isinstance(params.get("name"), str):
        return params["name"]
    if method == "resources/read" and isinstance(params.get("uri"), str):
        return params["uri"]
    if method in ("tasks/get", "tasks/update", "tasks/cancel") and isinstance(
        params.get("taskId"), str
    ):
        return params["taskId"]
    return None
