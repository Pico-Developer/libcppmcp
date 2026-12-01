# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""MCP 2026-07-28 coverage for core server surfaces and live notifications.

Exercises tools/resources/prompts/completion result shapes and error modes,
progress notifications and monotonic-token enforcement, subscriptions, and the
Task lifecycle over both stdio and HTTP transports.
"""

import json

import pytest

from _harness import BaseClient, HttpClient, StdioClient, poll_task, require
from _harness.integration import (
    HEADER_MISMATCH,
    INVALID_PARAMS,
    METHOD_NOT_FOUND,
    MISSING_CAPABILITY,
    TASKS_EXTENSION,
    TRANSPORTS,
    _enable_tasks,
    _error,
    _make_discovered,
    _require_error_code,
    _require_no_notification,
    _result,
    _start_task,
    _tool_call,
)


def test_tools_list_shapes(discovered_client: BaseClient) -> None:
    tools = _result(discovered_client.request("tools/list", {})).get("tools", [])
    names = {t.get("name") for t in tools}
    for expected in {"test_echo", "test_progress", "test_cancellable_sleep", "test_tool_metadata"}:
        require(expected in names, f"tools/list missing {expected}: {sorted(names)}")
    for t in tools:
        require(isinstance(t.get("name"), str) and t.get("name"), f"tool missing name: {t}")
        require(isinstance(t.get("inputSchema"), dict), f"tool missing inputSchema object: {t}")


def test_tools_call_echo_and_structured(discovered_client: BaseClient) -> None:
    result = _tool_call(discovered_client, "test_echo", {"message": "hi"})
    content = result.get("content", [])
    require(isinstance(content, list) and content, f"tools/call content must be a non-empty array: {result}")
    require(all(isinstance(c, dict) and "type" in c for c in content), f"content blocks must have type: {result}")
    require(result.get("resultType", "complete") == "complete",
             f"ordinary tool result must carry resultType=complete: {result}")


def test_tools_call_unknown_tool(discovered_client: BaseClient) -> None:
    resp = discovered_client.request("tools/call", {"name": "does_not_exist", "arguments": {}})
    _require_error_code(resp, INVALID_PARAMS)


def test_tools_call_input_validation_is_tool_error(discovered_client: BaseClient) -> None:
    """SEP-1303: input-constraint violations are Tool Execution Errors (isError), not protocol errors."""
    resp = discovered_client.request(
        "tools/call",
        {"name": "test_cancellable_sleep", "arguments": {"totalMs": "not-a-number"}},
    )
    require("error" not in resp, f"input validation must not be a protocol error: {resp}")
    result = _result(resp)
    require(result.get("isError") is True, f"input validation failure must set isError: {result}")

@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tools_call_progress_notifications(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        client.events.clear_notifications()
        # The progress notification rides the request's own response stream; a
        # progressToken forces an SSE response on HTTP.
        client.request(
            "tools/call",
            {"name": "test_progress", "arguments": {"steps": 3, "delayMs": 10}, "_meta": {"progressToken": "p-cov-1"}},
            timeout_s=8.0,
        )
        note = client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == "p-cov-1",
        )
        require("progress" in note.get("params", {}), f"progress notification missing progress field: {note}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_progress_invalid_token_is_rejected(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        for invalid_token in ({"bad": True}, True, ["p"], 1.5):
            client.events.clear_notifications()
            response = client.request(
                "tools/call",
                {
                    "name": "test_progress",
                    "arguments": {"steps": 1, "delayMs": 0},
                    "_meta": {"progressToken": invalid_token},
                },
                timeout_s=5.0,
            )
            _require_error_code(response, INVALID_PARAMS)
            _require_no_notification(client, "notifications/progress")

        result = _result(
            client.request(
                "tools/call",
                {"name": "test_progress", "arguments": {"steps": 1, "delayMs": 0}},
                timeout_s=5.0,
            )
        )
        require(
            result.get("structuredContent", {}).get("progressTokenProvided")
            is False,
            f"absent progress token was not handled normally: {result}",
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_progress_state_cleared_after_completed_request(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        req_id = "progress-reuse"
        token = "progress-reuse-token"

        client.events.clear_notifications()
        client.request_with_id(
            req_id,
            "tools/call",
            {"name": "test_progress", "arguments": {"steps": 3, "delayMs": 0}, "_meta": {"progressToken": token}},
            timeout_s=5.0,
        )
        client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == token
            and n.get("params", {}).get("progress") == 3,
        )

        client.events.clear_notifications()
        client.events.clear_response(req_id)
        client.request_with_id(
            req_id,
            "tools/call",
            {"name": "test_progress", "arguments": {"steps": 1, "delayMs": 0}, "_meta": {"progressToken": token}},
            timeout_s=5.0,
        )
        client.wait_notification(
            "notifications/progress",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("progressToken") == token
            and n.get("params", {}).get("progress") == 0,
        )
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_lifecycle(transport: str) -> None:
    """SEP-2663: tasks/get poll to completion + tasks/cancel on a terminal task is an idempotent ack."""
    client = _make_discovered(transport)
    try:
        _enable_tasks(client)
        task_id = _start_task(
            client, "test_cancellable_sleep", {"totalMs": 200, "tickMs": 20, "emitProgress": False},
        )

        got = _result(client.request("tasks/get", {"taskId": task_id}))
        require(got.get("taskId") == task_id, f"tasks/get returned wrong task: {got}")
        require(got.get("resultType") == "complete", f"tasks/get must be a complete result: {got}")

        done = poll_task(client, task_id, timeout_s=5.0)
        require(done.get("status") == "completed", f"task should complete: {done}")
        require("result" in done, f"completed tasks/get must carry the tool result: {done}")

        # tasks/cancel on a KNOWN task that already reached a terminal status is
        # acknowledged with an empty result (idempotent no-op), not rejected.
        # An error is reserved for an UNKNOWN taskId. See SEP-2663.
        cancel = client.request("tasks/cancel", {"taskId": task_id})
        require("result" in cancel, f"tasks/cancel on a terminal task must ack: {cancel}")
        require(cancel["result"].get("resultType") == "complete",
                 f"tasks/cancel ack must be resultType=complete: {cancel}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_cancel(transport: str) -> None:
    """tasks/cancel acks and transitions a running task to cancelled."""
    client = _make_discovered(transport)
    try:
        _enable_tasks(client)
        task_id = _start_task(
            client, "test_cancellable_sleep", {"totalMs": 3000, "tickMs": 25, "emitProgress": False},
        )
        ack = client.request("tasks/cancel", {"taskId": task_id}, timeout_s=5.0)
        require("result" in ack, f"tasks/cancel should ack: {ack}")
        state = poll_task(client, task_id, timeout_s=5.0)
        require(state.get("status") == "cancelled", f"task should be cancelled: {state}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_gated_on_extension(transport: str) -> None:
    """Without the tasks extension a task-capable tool runs inline (resultType complete)."""
    client = _make_discovered(transport)
    try:
        # No tasks extension declared by _discover.
        inline = _tool_call(client, "test_cancellable_sleep", {"totalMs": 50, "tickMs": 25, "emitProgress": False})
        require(inline.get("resultType", "complete") == "complete",
                 f"non-tasks client should run inline: {inline}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_tasks_get_unknown(transport: str) -> None:
    """Unknown taskId is -32602; HTTP rejects missing Task routing metadata first."""
    client = _make_discovered(transport)
    try:
        _enable_tasks(client)
        _require_error_code(client.request("tasks/get", {"taskId": "does-not-exist"}), INVALID_PARAMS)
        missing_code = HEADER_MISMATCH if transport == "http" else INVALID_PARAMS
        _require_error_code(client.request("tasks/get", {}), missing_code)
    finally:
        client.close()


def test_resources_list_and_read_union(discovered_client: BaseClient) -> None:
    listing = _result(discovered_client.request("resources/list", {}))
    resources = listing.get("resources", [])
    uris = {r.get("uri") for r in resources}
    require("test://static/text" in uris, f"resources/list missing static text resource: {sorted(uris)}")

    text = _result(discovered_client.request("resources/read", {"uri": "test://static/text"}))
    contents = text.get("contents", [])
    require(contents and "text" in contents[0], f"text resource read missing text: {text}")

    blob = _result(discovered_client.request("resources/read", {"uri": "test://static/blob"}))
    bc = blob.get("contents", [])
    require(bc and "blob" in bc[0] and "text" not in bc[0], f"blob read must be blob-only union: {blob}")


def test_resources_read_not_found(discovered_client: BaseClient) -> None:
    # A missing resource is -32602 (Invalid params).
    resp = discovered_client.request("resources/read", {"uri": "test://does/not/exist"})
    _require_error_code(resp, INVALID_PARAMS)


def test_resources_templates_list(discovered_client: BaseClient) -> None:
    result = _result(discovered_client.request("resources/templates/list", {}))
    templates = result.get("resourceTemplates", [])
    require(isinstance(templates, list) and templates, f"resources/templates/list empty: {result}")
    require(all(isinstance(t.get("uriTemplate"), str) for t in templates), f"template missing uriTemplate: {templates}")
    # ResourceTemplate.arguments is not part of this schema.
    require(not [t for t in templates if "arguments" in t],
             f"resource template arguments must not be emitted: {templates}")


def test_subscriptions_resources_updated_http() -> None:
    """resources/updated is delivered on a subscriptions/listen stream (HTTP)."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        client.events.clear_notifications()
        client.open_listen_stream({"resourceSubscriptions": ["test://static/text"]})
        client.wait_notification("notifications/subscriptions/acknowledged", timeout_s=5.0)
        _tool_call(client, "test_notify_resource_updated", {"uri": "test://static/text"})
        client.wait_notification(
            "notifications/resources/updated",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("uri") == "test://static/text",
        )
    finally:
        client.close()


INVALID_SUBSCRIPTION_PARAMS = [
    {},
    {"toolsListChanged": True},
    {"notifications": []},
    {"notifications": {"toolsListChanged": "yes"}},
    {"notifications": {"resourceSubscriptions": ["test://ok", 7]}},
    {"notifications": {"taskIds": "task-1"}},
]


@pytest.mark.parametrize("params", INVALID_SUBSCRIPTION_PARAMS)
def test_subscriptions_reject_invalid_filter_shapes_http(params: dict) -> None:
    """subscriptions/listen requires a typed params.notifications object."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        request_id, thread = client.open_raw_listen_stream(params)
        response = client.events.wait_response(request_id, timeout_s=5.0)
        _require_error_code(response, INVALID_PARAMS)
        thread.join(timeout=2.0)
        require(not thread.is_alive(), f"invalid listen request left stream open: {params}")
    finally:
        client.close()


@pytest.mark.parametrize("params", INVALID_SUBSCRIPTION_PARAMS)
def test_subscriptions_reject_invalid_filter_shapes_stdio(params: dict) -> None:
    """The stdio path enforces the same subscriptions/listen schema."""
    client = _make_discovered("stdio")
    assert isinstance(client, StdioClient)
    try:
        response = client.request("subscriptions/listen", params)
        _require_error_code(response, INVALID_PARAMS)
    finally:
        client.close()


def test_subscriptions_task_filter_requires_tasks_capability_http() -> None:
    """Task subscriptions are gated by the tasks extension capability."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        request_id, thread = client.open_raw_listen_stream(
            {"notifications": {"taskIds": ["task-1"]}}
        )
        response = client.events.wait_response(request_id, timeout_s=5.0)
        _require_error_code(response, MISSING_CAPABILITY)
        required = (
            response.get("error", {})
            .get("data", {})
            .get("requiredCapabilities", {})
            .get("extensions", {})
        )
        require(
            TASKS_EXTENSION in required,
            f"missing-capability response must name tasks extension: {response}",
        )
        thread.join(timeout=2.0)
        require(not thread.is_alive(), "rejected task subscription left stream open")
    finally:
        client.close()


def test_subscriptions_task_filter_requires_tasks_capability_stdio() -> None:
    """Task notification filters require the tasks extension over stdio too."""
    client = _make_discovered("stdio")
    assert isinstance(client, StdioClient)
    try:
        response = client.request(
            "subscriptions/listen",
            {"notifications": {"taskIds": ["task-1"]}},
        )
        _require_error_code(response, MISSING_CAPABILITY)
        required = (
            response.get("error", {})
            .get("data", {})
            .get("requiredCapabilities", {})
            .get("extensions", {})
        )
        require(
            TASKS_EXTENSION in required,
            f"missing-capability response must name tasks extension: {response}",
        )
    finally:
        client.close()


def test_subscriptions_list_changed_http() -> None:
    """list_changed notifications are delivered on a subscriptions/listen stream (HTTP)."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        client.events.clear_notifications()
        client.open_listen_stream(
            {"toolsListChanged": True, "promptsListChanged": True, "resourcesListChanged": True}
        )
        ack = client.wait_notification(
            "notifications/subscriptions/acknowledged", timeout_s=5.0
        )
        require(
            ack.get("params", {}).get("notifications")
            == {
                "toolsListChanged": True,
                "promptsListChanged": True,
                "resourcesListChanged": True,
            },
            f"acknowledgement must echo accepted filters: {ack}",
        )

        _tool_call(client, "test_registry_mutate", {"kind": "tool", "op": "add", "id": "cov1"})
        client.wait_notification("notifications/tools/list_changed", timeout_s=5.0)
        _tool_call(client, "test_registry_mutate", {"kind": "tool", "op": "remove", "id": "cov1"})

        _tool_call(client, "test_registry_mutate", {"kind": "resource", "op": "add", "id": "cov1"})
        client.wait_notification("notifications/resources/list_changed", timeout_s=5.0)
        _tool_call(client, "test_registry_mutate", {"kind": "resource", "op": "remove", "id": "cov1"})

        _tool_call(client, "test_registry_mutate", {"kind": "prompt", "op": "add", "id": "cov1"})
        client.wait_notification("notifications/prompts/list_changed", timeout_s=5.0)
        _tool_call(client, "test_registry_mutate", {"kind": "prompt", "op": "remove", "id": "cov1"})
    finally:
        client.close()


def test_subscriptions_tasks_notifications_http() -> None:
    """notifications/tasks are delivered for subscribed task ids (HTTP)."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        _enable_tasks(client)
        task_id = _start_task(
            client, "test_cancellable_sleep", {"totalMs": 1500, "tickMs": 40, "emitProgress": False},
        )
        client.events.clear_notifications()
        client.open_listen_stream({"taskIds": [task_id]})
        ack = client.wait_notification(
            "notifications/subscriptions/acknowledged", timeout_s=5.0
        )
        require(
            ack.get("params", {}).get("notifications", {}).get("taskIds")
            == [task_id],
            f"task acknowledgement must echo accepted taskIds: {ack}",
        )
        note = client.wait_notification(
            "notifications/tasks",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("taskId") == task_id,
        )
        require("status" in note.get("params", {}), f"notifications/tasks missing status: {note}")
        require(
            "resultType" not in note.get("params", {}),
            f"notifications/tasks carries Task state, not a Result: {note}",
        )
    finally:
        client.close()


def test_http_sse_disables_proxy_buffering() -> None:
    """2026-07-28 Streamable HTTP recommends disabling reverse-proxy buffering."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        payload = {
            "jsonrpc": "2.0",
            "id": "sse-headers",
            "method": "tools/call",
            "params": client._inject_meta(
                "tools/call",
                {
                    "name": "test_echo",
                    "arguments": {"message": "header-check"},
                },
            ),
        }
        status, headers, _body = client._http_post(payload, timeout_s=5.0)
        require(status == 200, f"streamed tools/call failed: {status}")
        require(
            "text/event-stream" in headers.get("content-type", ""),
            f"tools/call must use an SSE response: {headers}",
        )
        require(
            headers.get("x-accel-buffering", "").lower() == "no",
            f"SSE response must disable proxy buffering: {headers}",
        )
    finally:
        client.close()


def test_subscription_id_present_on_stream_messages_http() -> None:
    """Every subscriptions/listen message carries _meta.io.modelcontextprotocol/subscriptionId (SEP-2575)."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        client.events.clear_notifications()
        client.open_listen_stream({"resourceSubscriptions": ["test://static/text"]})

        ack = client.wait_notification("notifications/subscriptions/acknowledged", timeout_s=5.0)
        ack_sub = ack.get("params", {}).get("_meta", {}).get(
            "io.modelcontextprotocol/subscriptionId")
        require(ack_sub is not None,
                f"acknowledged frame must carry subscriptionId: {ack}")
        require(
            ack.get("params", {}).get("notifications")
            == {"resourceSubscriptions": ["test://static/text"]},
            f"acknowledged frame must carry accepted notifications: {ack}",
        )

        _tool_call(client, "test_notify_resource_updated", {"uri": "test://static/text"})
        upd = client.wait_notification(
            "notifications/resources/updated",
            timeout_s=5.0,
            predicate=lambda n: n.get("params", {}).get("uri") == "test://static/text",
        )
        upd_sub = upd.get("params", {}).get("_meta", {}).get(
            "io.modelcontextprotocol/subscriptionId")
        require(upd_sub is not None,
                f"resources/updated on a listen stream must carry subscriptionId: {upd}")
        # Both frames must reference the SAME subscription id (the listen request id).
        require(ack_sub == upd_sub,
                f"subscriptionId must be stable across a stream: {ack_sub} != {upd_sub}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_cacheable_results_carry_hints(transport: str) -> None:
    """SEP-2549: list/read complete results MUST carry ttlMs (>=0) and cacheScope."""
    client = _make_discovered(transport)
    try:
        for method in ("tools/list", "prompts/list", "resources/list",
                       "resources/templates/list"):
            result = _result(client.request(method, {}))
            require(result.get("resultType") == "complete",
                     f"{method} must be resultType=complete: {result}")
            require(isinstance(result.get("ttlMs"), int) and result["ttlMs"] >= 0,
                     f"{method} must carry ttlMs>=0: {result}")
            require(result.get("cacheScope") in ("public", "private"),
                     f"{method} must carry cacheScope: {result}")
        # resources/read of an existing resource is cacheable too.
        read = _result(client.request("resources/read", {"uri": "test://static/text"}))
        require(read.get("resultType") == "complete",
                 f"resources/read must be resultType=complete: {read}")
        require(isinstance(read.get("ttlMs"), int) and read["ttlMs"] >= 0,
                 f"resources/read must carry ttlMs>=0: {read}")
        require(read.get("cacheScope") in ("public", "private"),
                 f"resources/read must carry cacheScope: {read}")
    finally:
        client.close()


def test_http_status_codes_for_protocol_errors() -> None:
    """SEP-2243: -32601 -> 404, -32021/-32022 -> 400; in-band tool errors stay 200."""
    client = _make_discovered("http")
    assert isinstance(client, HttpClient)
    try:
        # Unknown method -> 404 + -32601.
        status, _headers, body = client.raw_request("no/such/method", {})
        require(status == 404, f"unknown method must be HTTP 404: status={status} body={body}")
        require(json.loads(body).get("error", {}).get("code") == METHOD_NOT_FOUND,
                 f"unknown method must be -32601: {body}")

        # tasks/get without the tasks extension -> 400 + -32021 (capability-first).
        status2, _h2, body2 = client.raw_request("tasks/get", {"taskId": "x"})
        require(status2 == 400, f"missing-capability must be HTTP 400: status={status2} body={body2}")
        require(json.loads(body2).get("error", {}).get("code") == MISSING_CAPABILITY,
                 f"missing tasks capability must be -32021: {body2}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_prompts_list_and_get(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        prompts = _result(client.request("prompts/list", {})).get("prompts", [])
        names = {p.get("name") for p in prompts}
        require("test_hello" in names, f"prompts/list missing test_hello: {sorted(names)}")

        got = _result(client.request("prompts/get", {"name": "test_hello", "arguments": {"name": "Ada"}}))
        msgs = got.get("messages", [])
        require(isinstance(msgs, list) and msgs, f"prompts/get returned no messages: {got}")
        require(all(m.get("role") in ("user", "assistant") for m in msgs), f"prompt message role invalid: {msgs}")

        missing = client.request("prompts/get", {"name": "test_hello", "arguments": {}})
        _require_error_code(missing, INVALID_PARAMS)

        unknown = client.request("prompts/get", {"name": "nope", "arguments": {}})
        _require_error_code(unknown, INVALID_PARAMS)
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_prompt_argument_title(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        prompts = _result(client.request("prompts/list", {})).get("prompts", [])
        hello = next((p for p in prompts if p.get("name") == "test_hello"), None)
        require(hello is not None, "test_hello prompt missing")
        args = hello.get("arguments", [])
        require(args and any("title" in a for a in args), f"prompt argument should expose title: {args}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_completion_complete(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        resp = client.request(
            "completion/complete",
            {
                "ref": {"type": "ref/prompt", "name": "test_hello"},
                "argument": {"name": "name", "value": "A"},
            },
        )
        completion = _result(resp).get("completion", {})
        require(isinstance(completion.get("values"), list), f"completion/complete must return completion.values: {resp}")
        require(len(completion.get("values", [])) <= 100, "completion values must be capped at 100")
        require(
            _result(resp).get("_meta", {}).get("com.example/completion")
            == "test_hello",
            f"completion result metadata was not preserved: {resp}",
        )

        context_response = client.request(
            "completion/complete",
            {
                "ref": {"type": "ref/prompt", "name": "test_hello"},
                "argument": {"name": "name", "value": "A"},
                "context": {"arguments": {"limit": "one"}},
            },
        )
        context_completion = _result(context_response).get("completion", {})
        require(
            len(context_completion.get("values", [])) == 1
            and context_completion.get("hasMore") is True,
            f"completion context string map was not delivered: {context_response}",
        )

        resource_resp = client.request(
            "completion/complete",
            {
                "ref": {
                    "type": "ref/resource",
                    "uri": "test://templated/{name}",
                },
                "argument": {"name": "name", "value": "f"},
            },
        )
        resource_completion = _result(resource_resp).get("completion", {})
        require(
            resource_completion.get("values") == ["foo", "bar", "baz"],
            f"resource-template completion failed: {resource_resp}",
        )

        malformed_resource_ref = client.request(
            "completion/complete",
            {
                "ref": {"type": "ref/resource", "uri": "test://{name:0}"},
                "argument": {"name": "name", "value": "f"},
            },
        )
        _require_error_code(malformed_resource_ref, INVALID_PARAMS)
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_prompt_and_completion_argument_maps_require_string_values(
    transport: str,
) -> None:
    """Schema-defined prompt/completion argument maps reject non-string values."""
    client = _make_discovered(transport)
    try:
        prompt = client.request(
            "prompts/get",
            {"name": "test_hello", "arguments": {"name": 42}},
        )
        _require_error_code(prompt, INVALID_PARAMS)

        completion = client.request(
            "completion/complete",
            {
                "ref": {"type": "ref/prompt", "name": "test_hello"},
                "argument": {"name": "name", "value": "A"},
                "context": {"arguments": {"language": False}},
            },
        )
        _require_error_code(completion, INVALID_PARAMS)
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_pagination_cursor(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        first = _result(client.request("tools/list", {"limit": 1}))
        require(len(first.get("tools", [])) == 1, f"limit=1 must return one tool: {first}")
        cursor = first.get("nextCursor")
        require(isinstance(cursor, str) and cursor.startswith("mcp-offset:"), f"expected opaque nextCursor: {first}")

        second = _result(client.request("tools/list", {"cursor": cursor, "limit": 1}))
        require(isinstance(second.get("tools"), list), f"second page invalid: {second}")

        bad = client.request("tools/list", {"cursor": "not-a-valid-cursor"})
        _require_error_code(bad, INVALID_PARAMS)

        oo = client.request("tools/list", {"cursor": "mcp-offset:999999"}).get("result", {}).get("tools", [])
        require(isinstance(oo, list) and len(oo) == 0, f"out-of-range cursor should be empty: {oo}")
    finally:
        client.close()


@pytest.mark.parametrize("transport", TRANSPORTS)
def test_jsonrpc_method_not_found(transport: str) -> None:
    client = _make_discovered(transport)
    try:
        resp = client.request("this/method/does/not/exist", {})
        _require_error_code(resp, METHOD_NOT_FOUND)
    finally:
        client.close()


# ===========================================================================
# MRTR sampling (SEP-2322) across tools/call, prompts/get, resources/read
# ===========================================================================
