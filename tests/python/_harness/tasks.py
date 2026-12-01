# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Task-related test helpers."""

import time

from .assertions import TestFailure, require
from .clients import BaseClient
from .utils import now


def tool_call(client: BaseClient, name: str, arguments: dict, *, progress_token: str | None = None) -> dict:
    """Call a tool and return its result dict."""
    params = {"name": name, "arguments": arguments}
    if progress_token is not None:
        params["_meta"] = {"progressToken": progress_token}
    resp = client.request("tools/call", params)
    require("result" in resp, f"tools/call missing result: {resp}")
    return resp["result"]


def poll_task(
    client: BaseClient,
    task_id: str,
    *,
    timeout_s: float = 5.0,
    until=None,
) -> dict:
    """Poll tasks/get until a predicate holds (default: terminal status)."""
    if until is None:
        until = lambda d: d.get("status") in ("completed", "failed", "cancelled")
    deadline = now() + timeout_s
    last: dict = {}
    while now() < deadline:
        last = client.request("tasks/get", {"taskId": task_id}).get("result", {})
        if until(last):
            return last
        time.sleep(0.05)
    raise TestFailure(f"Timed out polling task {task_id}; last={last!r}")


def start_task(client: BaseClient, name: str, arguments: dict, *, progress_token: str | None = None) -> str:
    """Start a task-augmented tool call and return the task id."""
    params = {"name": name, "arguments": arguments}
    if progress_token is not None:
        params["_meta"] = {"progressToken": progress_token}
    resp = client.request("tools/call", params)
    result = resp.get("result", {})
    require(result.get("resultType") == "task", f"expected CreateTaskResult (resultType:task): {resp}")
    task_id = result.get("taskId")
    require(isinstance(task_id, str) and task_id, f"CreateTaskResult missing taskId: {resp}")
    return task_id
