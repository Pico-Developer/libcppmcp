# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""MCP 2026-07-28 coverage for MRTR (sampling/elicitation/roots) and Tasks.

Exercises the input_required round-trip across tools/call, prompts/get, and
resources/read, the client-capability gates that forbid unsolicited input
requests, and the Tasks extension lifecycle (create/poll/update/cancel).
"""

import json

import pytest

from _harness import poll_task, require
from _harness.integration import (
    INVALID_PARAMS,
    TRANSPORTS,
    _enable_tasks,
    _error,
    _make_client,
    _make_discovered,
    _require_error_code,
    _result,
    _start_task,
    _tool_call,
)


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_sampling_mrtr_tools_call(transport: str) -> None:
    """tools/call returns input_required carrying a sampling request; retry completes."""
    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        first = _result(client.request("tools/call", {"name": "test_sampling", "arguments": {"question": "ping?"}}))
        require(first.get("resultType") == "input_required", f"expected input_required result: {first}")
        input_requests = first.get("inputRequests", {})
        require("q" in input_requests, f"expected inputRequests['q']: {first}")
        sampling_req = input_requests["q"]
        require(sampling_req.get("method") == "sampling/createMessage",
                 f"expected sampling/createMessage input request: {first}")
        require("messages" in sampling_req.get("params", {}), f"sampling request params missing messages: {first}")
        request_state = first.get("requestState")
        require(isinstance(request_state, str) and request_state, f"expected non-empty requestState: {first}")

        sampled = {"role": "assistant", "content": {"type": "text", "text": "pong"},
                   "model": "test-model", "stopReason": "endTurn"}
        second = _result(client.request(
            "tools/call",
            {"name": "test_sampling", "arguments": {"question": "ping?"},
             "inputResponses": {"q": sampled}, "requestState": request_state},
        ))
        require(second.get("resultType") == "complete", f"retry should complete: {second}")
        structured = second.get("structuredContent", {})
        require(structured.get("sampledText") == "pong", f"sampled text should round-trip: {second}")
        require(structured.get("model") == "test-model", f"sampled model should round-trip: {second}")
        require(structured.get("requestState") == request_state, f"requestState should be echoed through: {second}")
    finally:
        client.close()

@pytest.mark.parametrize("transport", TRANSPORTS)
def test_sampling_capability_gate(transport: str) -> None:
    """Without the sampling capability the tool degrades to a normal complete result."""
    client = _make_discovered(transport)
    try:
        result = _result(client.request("tools/call", {"name": "test_sampling", "arguments": {"question": "ping?"}}))
        require(result.get("resultType") == "complete", f"without sampling the tool should complete: {result}")
        structured = result.get("structuredContent", {})
        require(structured.get("samplingSupported") is False, f"tool should report sampling unsupported: {result}")
        require("inputRequests" not in result, f"no input requests when sampling unsupported: {result}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_sampling_mrtr_prompts_get(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        first = _result(client.request("prompts/get", {"name": "test_sampling_prompt"}))
        require(first.get("resultType") == "input_required", f"expected input_required prompt result: {first}")
        sampling_req = first.get("inputRequests", {}).get("q", {})
        require(sampling_req.get("method") == "sampling/createMessage",
                 f"expected sampling request in prompt result: {first}")
        request_state = first.get("requestState")
        require(isinstance(request_state, str) and request_state, f"expected requestState: {first}")

        sampled = {"role": "assistant", "content": {"type": "text", "text": "MCP summary"},
                   "model": "test-model", "stopReason": "endTurn"}
        second = _result(client.request(
            "prompts/get",
            {"name": "test_sampling_prompt", "inputResponses": {"q": sampled}, "requestState": request_state},
        ))
        require(second.get("resultType") == "complete",
                 f"prompts/get final result must carry resultType=complete: {second}")
        joined = json.dumps(second.get("messages", []))
        require("MCP summary" in joined, f"sampled text should appear in prompt messages: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_sampling_mrtr_resources_read(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        first = _result(client.request("resources/read", {"uri": "test://sampling/resource"}))
        require(first.get("resultType") == "input_required", f"expected input_required resource result: {first}")
        sampling_req = first.get("inputRequests", {}).get("q", {})
        require(sampling_req.get("method") == "sampling/createMessage",
                 f"expected sampling request in resource result: {first}")
        request_state = first.get("requestState")
        require(isinstance(request_state, str) and request_state, f"expected requestState: {first}")

        sampled = {"role": "assistant", "content": {"type": "text", "text": "file description"},
                   "model": "test-model", "stopReason": "endTurn"}
        second = _result(client.request(
            "resources/read",
            {"uri": "test://sampling/resource", "inputResponses": {"q": sampled}, "requestState": request_state},
        ))
        require(second.get("resultType") == "complete",
                 f"resources/read final result must carry resultType=complete: {second}")
        joined = json.dumps(second.get("contents", []))
        require("file description" in joined, f"sampled text should appear in resource contents: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_elicitation_mrtr_tools_call(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"elicitation": {}})
    try:
        first = _result(client.request("tools/call", {"name": "test_elicitation", "arguments": {}}))
        require(first.get("resultType") == "input_required", f"expected input_required: {first}")
        req = first.get("inputRequests", {}).get("e", {})
        require(req.get("method") == "elicitation/create", f"expected elicitation request: {first}")
        require("message" in req.get("params", {}), f"elicitation params missing message: {first}")
        request_state = first.get("requestState")
        require(isinstance(request_state, str) and request_state, f"expected requestState: {first}")

        elicited = {"action": "accept", "content": {"name": "Ada"}}
        second = _result(client.request(
            "tools/call",
            {"name": "test_elicitation", "arguments": {},
             "inputResponses": {"e": elicited}, "requestState": request_state},
        ))
        require(second.get("resultType") == "complete", f"retry should complete: {second}")
        structured = second.get("structuredContent", {})
        require(structured.get("content", {}).get("name") == "Ada", f"elicited content should round-trip: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_roots_mrtr_tools_call(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"roots": {}})
    try:
        first = _result(client.request("tools/call", {"name": "test_roots", "arguments": {}}))
        require(first.get("resultType") == "input_required", f"expected input_required: {first}")
        req = first.get("inputRequests", {}).get("r", {})
        require(req.get("method") == "roots/list", f"expected roots/list request: {first}")
        request_state = first.get("requestState")
        require(isinstance(request_state, str) and request_state, f"expected requestState: {first}")

        roots = {"roots": [{"uri": "file:///tmp/project", "name": "project"}]}
        second = _result(client.request(
            "tools/call",
            {"name": "test_roots", "arguments": {},
             "inputResponses": {"r": roots}, "requestState": request_state},
        ))
        structured = second.get("structuredContent", {})
        returned_roots = structured.get("roots", {}).get("roots", [])
        require(returned_roots and returned_roots[0].get("uri") == "file:///tmp/project",
                 f"roots should round-trip: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_elicitation_roots_capability_gate(transport: str) -> None:
    client = _make_client(transport)
    try:
        client.configure_client({})
        _result(client.request("server/discover", {}))
        elicitation = _result(client.request("tools/call", {"name": "test_elicitation", "arguments": {}}))
        roots = _result(client.request("tools/call", {"name": "test_roots", "arguments": {}}))
        require(elicitation.get("resultType") == "complete", f"elicitation should complete without cap: {elicitation}")
        require(roots.get("resultType") == "complete", f"roots should complete without cap: {roots}")
        require(elicitation.get("structuredContent", {}).get("elicitationSupported") is False,
                 f"elicitation unsupported should be reported: {elicitation}")
        require(roots.get("structuredContent", {}).get("rootsSupported") is False,
                 f"roots unsupported should be reported: {roots}")
        require("inputRequests" not in elicitation and "inputRequests" not in roots,
                 f"gated requests must not be emitted: {elicitation} {roots}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_elicitation_roots_mrtr_prompts_get(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"elicitation": {}, "roots": {}})
    try:
        first = _result(client.request("prompts/get", {"name": "test_elicitation_prompt"}))
        require(first.get("resultType") == "input_required", f"expected elicitation input_required: {first}")
        require(first.get("inputRequests", {}).get("e", {}).get("method") == "elicitation/create",
                 f"expected elicitation request: {first}")
        state = first.get("requestState")
        second = _result(client.request(
            "prompts/get",
            {"name": "test_elicitation_prompt", "inputResponses": {"e": {"action": "accept", "content": {"topic": "MCP"}}},
             "requestState": state},
        ))
        require("MCP" in json.dumps(second.get("messages", [])), f"elicitation should reach prompt: {second}")

        first = _result(client.request("prompts/get", {"name": "test_roots_prompt"}))
        require(first.get("inputRequests", {}).get("r", {}).get("method") == "roots/list",
                 f"expected roots request: {first}")
        state = first.get("requestState")
        second = _result(client.request(
            "prompts/get",
            {"name": "test_roots_prompt", "inputResponses": {"r": {"roots": [{"uri": "file:///tmp/p"}]}},
             "requestState": state},
        ))
        require("file:///tmp/p" in json.dumps(second.get("messages", [])), f"roots should reach prompt: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_elicitation_roots_mrtr_resources_read(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"elicitation": {}, "roots": {}})
    try:
        first = _result(client.request("resources/read", {"uri": "test://elicitation/resource"}))
        require(first.get("inputRequests", {}).get("e", {}).get("method") == "elicitation/create",
                 f"expected elicitation resource request: {first}")
        state = first.get("requestState")
        second = _result(client.request(
            "resources/read",
            {"uri": "test://elicitation/resource", "inputResponses": {"e": {"action": "accept", "content": {"variant": "blue"}}},
             "requestState": state},
        ))
        require("blue" in json.dumps(second.get("contents", [])), f"elicitation should reach resource: {second}")

        first = _result(client.request("resources/read", {"uri": "test://roots/resource"}))
        require(first.get("inputRequests", {}).get("r", {}).get("method") == "roots/list",
                 f"expected roots resource request: {first}")
        state = first.get("requestState")
        second = _result(client.request(
            "resources/read",
            {"uri": "test://roots/resource", "inputResponses": {"r": {"roots": [{"uri": "file:///tmp/r"}]}},
             "requestState": state},
        ))
        require("file:///tmp/r" in json.dumps(second.get("contents", [])), f"roots should reach resource: {second}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_input_required_mrtr(transport: str) -> None:
    """SEP-2663 + SEP-2322: a task-augmented sampling tool pauses at input_required,
    resumes via tasks/update, and completes."""
    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        _enable_tasks(client, extra_capabilities={"sampling": {}})
        task_id = _start_task(client, "test_sampling", {"question": "ping?"})

        pending = poll_task(client, task_id, timeout_s=5.0,
                             until=lambda d: d.get("status") == "input_required")
        require(pending.get("status") == "input_required", f"task should await input: {pending}")
        sampling_req = pending.get("inputRequests", {}).get("q", {})
        require(sampling_req.get("method") == "sampling/createMessage",
                 f"expected sampling input request: {pending}")
        require("requestState" not in pending,
                f"task continuation state must remain server-owned: {pending}")

        sampled = {"role": "assistant", "content": {"type": "text", "text": "pong"},
                   "model": "test-model", "stopReason": "endTurn"}
        partial_ack = _result(client.request(
            "tasks/update",
            {"taskId": task_id, "inputResponses": {"unknown": {"ignored": True}}},
        ))
        require(partial_ack.get("resultType") == "complete",
                f"unknown task input keys should be ignored: {partial_ack}")
        still_pending = _result(client.request("tasks/get", {"taskId": task_id}))
        require(still_pending.get("status") == "input_required",
                f"unknown input must not resume the task: {still_pending}")
        ack = _result(client.request(
            "tasks/update",
            {"taskId": task_id, "inputResponses": {"q": sampled}},
        ))
        require(isinstance(ack, dict), f"tasks/update should ack: {ack}")

        final = poll_task(client, task_id, timeout_s=5.0)
        require(final.get("status") == "completed", f"resumed task should complete: {final}")
        structured = final.get("result", {}).get("structuredContent", {})
        require(structured.get("sampledText") == "pong", f"resumed task should carry sampled text: {final}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_update_rejects_malformed_known_input_response(
    transport: str,
) -> None:
    """Malformed known responses fail without consuming the pending request."""

    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        _enable_tasks(client, extra_capabilities={"sampling": {}})
        task_id = _start_task(client, "test_sampling", {"question": "ping?"})
        pending = poll_task(
            client,
            task_id,
            timeout_s=5.0,
            until=lambda task: task.get("status") == "input_required",
        )
        require(
            pending.get("inputRequests", {}).get("q", {}).get("method")
            == "sampling/createMessage",
            f"expected sampling input request: {pending}",
        )

        malformed = client.request(
            "tasks/update",
            {
                "taskId": task_id,
                "inputResponses": {
                    "q": {"role": "assistant", "content": {"type": "text"}}
                },
            },
        )
        _require_error_code(malformed, INVALID_PARAMS)

        still_pending = _result(
            client.request("tasks/get", {"taskId": task_id})
        )
        require(
            still_pending.get("status") == "input_required"
            and "q" in still_pending.get("inputRequests", {}),
            f"malformed response consumed the outstanding request: {still_pending}",
        )

        valid = {
            "role": "assistant",
            "content": {"type": "text", "text": "pong"},
            "model": "test-model",
        }
        _result(
            client.request(
                "tasks/update",
                {"taskId": task_id, "inputResponses": {"q": valid}},
            )
        )
        final = poll_task(client, task_id, timeout_s=5.0)
        require(
            final.get("status") == "completed",
            f"valid retry did not resume the task: {final}",
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_partial_input_updates_accumulate(transport: str) -> None:
    """Partial task updates keep only unanswered requests outstanding."""
    client = _make_discovered(
        transport, extra_capabilities={"sampling": {}, "roots": {}}
    )
    try:
        _enable_tasks(client, extra_capabilities={"sampling": {}, "roots": {}})
        task_id = _start_task(client, "test_multi_input", {})
        pending = poll_task(
            client,
            task_id,
            timeout_s=5.0,
            until=lambda task: task.get("status") == "input_required",
        )
        require(
            set(pending.get("inputRequests", {})) == {"sample", "roots"},
            f"multi-input task did not expose both requests: {pending}",
        )
        require(
            "requestState" not in pending,
            f"task continuation state leaked to the client: {pending}",
        )

        sampled = {
            "role": "assistant",
            "content": {"type": "text", "text": "pong"},
            "model": "test-model",
            "stopReason": "endTurn",
        }
        first_ack = _result(
            client.request(
                "tasks/update",
                {"taskId": task_id, "inputResponses": {"sample": sampled}},
            )
        )
        require(
            first_ack.get("resultType") == "complete",
            f"partial task update did not acknowledge: {first_ack}",
        )
        partially_pending = _result(
            client.request("tasks/get", {"taskId": task_id})
        )
        require(
            partially_pending.get("status") == "input_required"
            and set(partially_pending.get("inputRequests", {})) == {"roots"},
            f"partial update did not retain only unanswered roots: {partially_pending}",
        )

        second_ack = _result(
            client.request(
                "tasks/update",
                {
                    "taskId": task_id,
                    "inputResponses": {
                        "roots": {"roots": [{"uri": "file:///tmp/partial"}]}
                    },
                },
            )
        )
        require(
            second_ack.get("resultType") == "complete",
            f"second task update did not acknowledge: {second_ack}",
        )
        final = poll_task(client, task_id, timeout_s=5.0)
        require(final.get("status") == "completed", f"task did not resume: {final}")
        structured = final.get("result", {}).get("structuredContent", {})
        require(
            structured.get("sample", {}).get("content", {}).get("text")
            == "pong",
            f"accumulated sampling response missing: {final}",
        )
        require(
            structured.get("roots", {}).get("roots", [{}])[0].get("uri")
            == "file:///tmp/partial",
            f"accumulated roots response missing: {final}",
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_elicitation_roots_input_required_mrtr(transport: str) -> None:
    client = _make_discovered(transport, extra_capabilities={"elicitation": {}, "roots": {}})
    try:
        _enable_tasks(client, extra_capabilities={"elicitation": {}, "roots": {}})

        task_id = _start_task(client, "test_elicitation", {})
        pending = poll_task(client, task_id, timeout_s=5.0,
                             until=lambda d: d.get("status") == "input_required")
        require(pending.get("inputRequests", {}).get("e", {}).get("method") == "elicitation/create",
                 f"task should request elicitation: {pending}")
        malformed = client.request(
            "tasks/update",
            {"taskId": task_id, "inputResponses": {
                "e": {"action": "accept", "content": {"name": 17}}
            }},
        )
        _require_error_code(malformed, INVALID_PARAMS)
        still_pending = _result(
            client.request("tasks/get", {"taskId": task_id})
        )
        require(
            still_pending.get("status") == "input_required"
            and "e" in still_pending.get("inputRequests", {}),
            f"invalid elicitation response consumed the request: {still_pending}",
        )
        _result(client.request(
            "tasks/update",
            {"taskId": task_id, "inputResponses": {
                "e": {"action": "accept", "content": {"name": "Task Ada"}}
            }},
        ))
        final = poll_task(client, task_id, timeout_s=5.0)
        require(final.get("status") == "completed", f"elicitation task should complete: {final}")
        require(final.get("result", {}).get("structuredContent", {}).get("content", {}).get("name") == "Task Ada",
                 f"elicitation task should carry response: {final}")

        task_id = _start_task(client, "test_roots", {})
        pending = poll_task(client, task_id, timeout_s=5.0,
                             until=lambda d: d.get("status") == "input_required")
        require(pending.get("inputRequests", {}).get("r", {}).get("method") == "roots/list",
                 f"task should request roots: {pending}")
        _result(client.request(
            "tasks/update",
            {"taskId": task_id, "inputResponses": {
                "r": {"roots": [{"uri": "file:///tmp/task"}]}
            }},
        ))
        final = poll_task(client, task_id, timeout_s=5.0)
        require(final.get("status") == "completed", f"roots task should complete: {final}")
        roots = final.get("result", {}).get("structuredContent", {}).get("roots", {}).get("roots", [])
        require(roots and roots[0].get("uri") == "file:///tmp/task",
                 f"roots task should carry response: {final}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_update_rejected_when_not_input_required(transport: str) -> None:
    """tasks/update for an unknown task, and for a task not awaiting input, is -32602."""
    client = _make_discovered(transport, extra_capabilities={"sampling": {}})
    try:
        _enable_tasks(client, extra_capabilities={"sampling": {}})
        unknown = client.request("tasks/update", {"taskId": "does-not-exist", "inputResponses": {}})
        _require_error_code(unknown, INVALID_PARAMS)

        task_id = _start_task(client, "test_cancellable_sleep", {"totalMs": 50, "tickMs": 10, "emitProgress": False})
        poll_task(client, task_id, timeout_s=5.0)
        rejected = client.request("tasks/update", {"taskId": task_id, "inputResponses": {}})
        _require_error_code(rejected, INVALID_PARAMS)
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_update_requires_input_responses(transport: str) -> None:
    """SEP-2663 requires an inputResponses object on tasks/update."""
    client = _make_discovered(transport)
    try:
        _enable_tasks(client)
        missing = client.request("tasks/update", {"taskId": "does-not-exist"})
        _require_error_code(missing, INVALID_PARAMS)
        require(
            "inputResponses" in _error(missing).get("message", ""),
            f"tasks/update missing inputResponses should be diagnosed first: {missing}",
        )
    finally:
        client.close()


# ===========================================================================
# Tool / resource / prompt metadata coverage
# ===========================================================================
