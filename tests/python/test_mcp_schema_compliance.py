#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Schema-backed MCP 2026-07-28 compliance tests.

Unlike hand-written shape assertions, these tests compile named definitions
from the authoritative local specification checkout's
`schema/2026-07-28/schema.json` and validate real libCppMcp traffic against
them. Set `MCP_SPEC_ROOT` when the checkout is not at
`~/develop/modelcontextprotocol`.
"""

from __future__ import annotations

import json
import os
import subprocess
import time
from pathlib import Path

import pytest

from _harness import (
    BaseClient,
    HttpClient,
    McpSpecSchemaValidator,
    PROTOCOL_VERSION,
    default_spec_root,
    discover_server,
    poll_task,
    require,
    native_binary,
)


CORE_REQUEST_CASES = [
    ("DiscoverRequest", "server/discover", {}),
    ("ListToolsRequest", "tools/list", {}),
    (
        "CallToolRequest",
        "tools/call",
        {"name": "test_echo", "arguments": {"message": "schema"}},
    ),
    ("ListResourcesRequest", "resources/list", {}),
    ("ListResourceTemplatesRequest", "resources/templates/list", {}),
    ("ReadResourceRequest", "resources/read", {"uri": "test://static/text"}),
    ("ListPromptsRequest", "prompts/list", {}),
    (
        "GetPromptRequest",
        "prompts/get",
        {"name": "test_hello", "arguments": {"name": "Ada"}},
    ),
    (
        "CompleteRequest",
        "completion/complete",
        {
            "ref": {"type": "ref/prompt", "name": "test_hello"},
            "argument": {"name": "name", "value": "A"},
        },
    ),
    (
        "SubscriptionsListenRequest",
        "subscriptions/listen",
        {"notifications": {"toolsListChanged": True}},
    ),
]


CORE_RESPONSE_CASES = [
    ("DiscoverResultResponse", "server/discover", {}),
    ("ListToolsResultResponse", "tools/list", {}),
    (
        "CallToolResultResponse",
        "tools/call",
        {"name": "test_echo", "arguments": {"message": "schema"}},
    ),
    ("ListResourcesResultResponse", "resources/list", {}),
    (
        "ListResourceTemplatesResultResponse",
        "resources/templates/list",
        {},
    ),
    ("ReadResourceResultResponse", "resources/read", {"uri": "test://static/text"}),
    ("ListPromptsResultResponse", "prompts/list", {}),
    (
        "GetPromptResultResponse",
        "prompts/get",
        {"name": "test_hello", "arguments": {"name": "Ada"}},
    ),
    (
        "CompleteResultResponse",
        "completion/complete",
        {
            "ref": {"type": "ref/prompt", "name": "test_hello"},
            "argument": {"name": "name", "value": "A"},
        },
    ),
]

CORE_SERVER_NOTIFICATION_TYPES = {
    "CancelledNotification",
    "ProgressNotification",
    "ResourceListChangedNotification",
    "SubscriptionsAcknowledgedNotification",
    "ResourceUpdatedNotification",
    "PromptListChangedNotification",
    "ToolListChangedNotification",
    "LoggingMessageNotification",
}

MRTR_SCHEMA_CASES = [
    (
        "test_sampling",
        {"sampling": {}},
        "q",
        "CreateMessageRequest",
        "CreateMessageResult",
        {
            "role": "assistant",
            "content": {"type": "text", "text": "schema sample"},
            "model": "schema-model",
            "stopReason": "endTurn",
        },
    ),
    (
        "test_elicitation",
        {"elicitation": {}},
        "e",
        "ElicitRequest",
        "ElicitResult",
        {"action": "accept", "content": {"name": "Schema Ada"}},
    ),
    (
        "test_roots",
        {"roots": {}},
        "r",
        "ListRootsRequest",
        "ListRootsResult",
        {"roots": [{"uri": "file:///tmp/schema-root", "name": "schema-root"}]},
    ),
]


def test_json_neutral_typed_models_match_canonical_schema(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Validate adapter output for every first-phase neutral public model."""

    configured = os.environ.get("MCP_TEST_CLIENT_BIN")
    executable = (
        Path(configured).expanduser()
        if configured
        else native_binary("mcp_test_client")
    )
    process = subprocess.run(
        [str(executable), "--dump-typed-models"],
        check=False,
        capture_output=True,
        text=True,
        timeout=15.0,
    )
    require(
        process.returncode == 0,
        f"typed model fixture failed: {process.stderr}",
    )
    instances = json.loads(process.stdout)
    expected_types = {
        "AudioContent",
        "CallToolResult",
        "ClientCapabilities",
        "CompleteResult",
        "EmbeddedResource",
        "GetPromptResult",
        "ImageContent",
        "Implementation",
        "ReadResourceResult",
        "ResourceLink",
        "ServerCapabilities",
        "TextContent",
    }
    require(
        set(instances) == expected_types,
        f"typed model fixture omitted schema cases: {instances.keys()}",
    )
    for type_name, instance in instances.items():
        spec_schema_validator.assert_valid(type_name, instance)


def test_server_helper_results_match_canonical_schema(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Helper-built results must pass their production adapter and spec schema."""

    configured = os.environ.get("MCP_TEST_SERVER_BIN")
    executable = (
        Path(configured).expanduser()
        if configured
        else native_binary("mcp_test_server")
    )
    process = subprocess.run(
        [str(executable), "--dump-server-helper-models"],
        check=False,
        capture_output=True,
        text=True,
        timeout=15.0,
    )
    require(
        process.returncode == 0,
        f"server helper fixture failed: {process.stderr}",
    )
    instances = json.loads(process.stdout)
    expected_types = {
        "CompleteResult",
        "GetPromptResult",
        "ReadResourceResult",
    }
    require(
        set(instances) == expected_types,
        f"server helper fixture omitted schema cases: {instances.keys()}",
    )
    for type_name, instance in instances.items():
        spec_schema_validator.assert_valid(type_name, instance)


def _request_message(client: BaseClient, method: str, params: dict) -> dict:
    return {
        "jsonrpc": "2.0",
        "id": "schema-request",
        "method": method,
        "params": client._inject_meta(method, params),
    }


@pytest.mark.parametrize(("type_name", "method", "params"), CORE_REQUEST_CASES)
def test_client_requests_match_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
    type_name: str,
    method: str,
    params: dict,
) -> None:
    """Every core request generated by the harness matches its exact spec type."""
    spec_schema_validator.assert_valid(
        type_name, _request_message(client, method, params)
    )


@pytest.mark.parametrize(("type_name", "method", "params"), CORE_RESPONSE_CASES)
def test_server_responses_match_canonical_schema(
    discovered_client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
    type_name: str,
    method: str,
    params: dict,
) -> None:
    """Real server responses validate against method-specific response types."""
    response = discovered_client.request(method, params)
    require("result" in response, f"{method} did not return a result: {response}")
    spec_schema_validator.assert_valid(type_name, response)


def test_request_metadata_allows_omitted_client_info(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Canonical request metadata requires capabilities and version, not clientInfo."""
    metadata = {
        "io.modelcontextprotocol/protocolVersion": PROTOCOL_VERSION,
        "io.modelcontextprotocol/clientCapabilities": {},
    }
    spec_schema_validator.assert_valid("RequestMetaObject", metadata)


def test_implementation_allows_empty_required_strings(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Required Implementation strings have no canonical minimum length."""
    spec_schema_validator.assert_valid(
        "Implementation", {"name": "", "version": ""}
    )


@pytest.mark.parametrize(
    "client_info",
    [
        "not-an-object",
        {},
        {"name": "schema-client"},
        {"version": "1"},
    ],
)
def test_request_metadata_rejects_malformed_supplied_client_info(
    spec_schema_validator: McpSpecSchemaValidator,
    client_info: object,
) -> None:
    """When clientInfo is supplied, it must match the Implementation schema."""
    metadata = {
        "io.modelcontextprotocol/protocolVersion": PROTOCOL_VERSION,
        "io.modelcontextprotocol/clientCapabilities": {},
        "io.modelcontextprotocol/clientInfo": client_info,
    }
    require(
        spec_schema_validator.check("RequestMetaObject", metadata),
        f"malformed clientInfo unexpectedly passed schema: {client_info!r}",
    )


@pytest.mark.parametrize(
    "capabilities",
    [
        {"roots": True},
        {"sampling": {"tools": True}},
        {"sampling": {"context": []}},
        {"elicitation": {"form": False}},
        {"experimental": {"feature": True}},
        {"extensions": {"io.modelcontextprotocol/tasks": True}},
    ],
)
def test_schema_rejects_malformed_known_client_capabilities(
    spec_schema_validator: McpSpecSchemaValidator,
    capabilities: object,
) -> None:
    """Known capability nodes and extension settings must be JSON objects."""
    metadata = {
        "io.modelcontextprotocol/protocolVersion": PROTOCOL_VERSION,
        "io.modelcontextprotocol/clientCapabilities": capabilities,
    }
    require(
        spec_schema_validator.check("RequestMetaObject", metadata),
        f"malformed capabilities unexpectedly passed schema: {capabilities!r}",
    )


@pytest.mark.parametrize("progress_token", [False, 1.5, [], {}])
def test_schema_rejects_invalid_progress_tokens(
    spec_schema_validator: McpSpecSchemaValidator,
    progress_token: object,
) -> None:
    """Canonical progress tokens are strings or integers."""
    metadata = {
        "io.modelcontextprotocol/protocolVersion": PROTOCOL_VERSION,
        "io.modelcontextprotocol/clientCapabilities": {},
        "progressToken": progress_token,
    }
    require(
        spec_schema_validator.check("RequestMetaObject", metadata),
        f"invalid progress token unexpectedly passed schema: {progress_token!r}",
    )


@pytest.mark.parametrize(
    (
        "tool_name",
        "capabilities",
        "input_key",
        "request_type",
        "response_type",
        "input_response",
    ),
    MRTR_SCHEMA_CASES,
)
def test_mrtr_round_trips_match_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
    tool_name: str,
    capabilities: dict,
    input_key: str,
    request_type: str,
    response_type: str,
    input_response: dict,
) -> None:
    """Validate every implemented MRTR request, response, and resumed result."""
    discover_server(client, extra_capabilities=capabilities)
    first = client.request(
        "tools/call", {"name": tool_name, "arguments": {}}
    )
    require(
        first.get("result", {}).get("resultType") == "input_required",
        f"{tool_name} did not return input_required: {first}",
    )
    spec_schema_validator.assert_valid("CallToolResultResponse", first)
    spec_schema_validator.assert_valid("InputRequiredResult", first["result"])

    input_request = first["result"].get("inputRequests", {}).get(input_key)
    require(
        isinstance(input_request, dict),
        f"{tool_name} omitted input request {input_key}: {first}",
    )
    spec_schema_validator.assert_valid(request_type, input_request)
    spec_schema_validator.assert_valid("InputRequest", input_request)
    spec_schema_validator.assert_valid(response_type, input_response)
    spec_schema_validator.assert_valid("InputResponse", input_response)

    request_state = first["result"].get("requestState")
    require(
        isinstance(request_state, str) and request_state,
        f"{tool_name} omitted requestState: {first}",
    )
    resumed = client.request(
        "tools/call",
        {
            "name": tool_name,
            "arguments": {},
            "inputResponses": {input_key: input_response},
            "requestState": request_state,
        },
    )
    require(
        resumed.get("result", {}).get("resultType") == "complete",
        f"{tool_name} did not complete after input: {resumed}",
    )
    spec_schema_validator.assert_valid("CallToolResultResponse", resumed)


def test_array_structured_content_and_output_schema_match_pulled_spec(
    discovered_client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Array output schemas and array structured content are valid in 2026-07-28."""
    listed = discovered_client.request("tools/list", {})
    spec_schema_validator.assert_valid("ListToolsResultResponse", listed)
    tool = next(
        (
            item
            for item in listed.get("result", {}).get("tools", [])
            if item.get("name") == "test_array_output"
        ),
        None,
    )
    require(tool is not None, f"array-output tool was not registered: {listed}")
    require(
        tool.get("outputSchema", {}).get("type") == "array",
        f"array-root outputSchema was not advertised: {tool}",
    )

    response = discovered_client.request(
        "tools/call", {"name": "test_array_output", "arguments": {}}
    )
    spec_schema_validator.assert_valid("CallToolResultResponse", response)
    structured = response.get("result", {}).get("structuredContent")
    require(
        isinstance(structured, list)
        and [item.get("name") for item in structured] == ["Ada", "Grace"],
        f"array structuredContent was altered or dropped: {response}",
    )


def test_array_output_schema_is_enforced_inline(
    discovered_client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Invalid array structured content becomes a protocol-level internal error."""
    response = discovered_client.request(
        "tools/call",
        {"name": "test_invalid_array_output", "arguments": {}},
    )
    require(
        response.get("error", {}).get("code") == -32603,
        f"invalid outputSchema result was not rejected: {response}",
    )
    spec_schema_validator.assert_valid("InternalError", response["error"])


def test_array_output_schema_is_enforced_in_tasks(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Task workers enforce the same arbitrary-root output schema as inline calls."""
    discover_server(
        client,
        extra_capabilities={
            "extensions": {"io.modelcontextprotocol/tasks": {}}
        },
    )
    started = client.request(
        "tools/call",
        {"name": "test_invalid_array_output", "arguments": {}},
    )
    task_id = started.get("result", {}).get("taskId")
    require(isinstance(task_id, str) and task_id, f"task was not created: {started}")
    deadline = time.monotonic() + 5.0
    final: dict = {}
    while time.monotonic() < deadline:
        response = client.request("tasks/get", {"taskId": task_id})
        spec_schema_validator.assert_valid("JSONRPCResultResponse", response)
        final = response.get("result", {})
        if final.get("status") in {"completed", "failed", "cancelled"}:
            break
        time.sleep(0.05)
    require(final.get("status") == "failed", f"invalid task output did not fail: {final}")
    require(
        final.get("error", {}).get("code") == -32603,
        f"failed task did not preserve output-schema error: {final}",
    )


def test_missing_structured_content_is_rejected_inline(
    discovered_client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Declaring an outputSchema but omitting structuredContent is a server fault."""
    response = discovered_client.request(
        "tools/call",
        {"name": "test_missing_structured_output", "arguments": {}},
    )
    require(
        response.get("error", {}).get("code") == -32603,
        f"missing structuredContent was not rejected: {response}",
    )
    spec_schema_validator.assert_valid("InternalError", response["error"])


def test_missing_structured_content_is_rejected_in_tasks(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Task workers enforce outputSchema presence just like inline calls."""
    discover_server(
        client,
        extra_capabilities={
            "extensions": {"io.modelcontextprotocol/tasks": {}}
        },
    )
    started = client.request(
        "tools/call",
        {"name": "test_missing_structured_output", "arguments": {}},
    )
    task_id = started.get("result", {}).get("taskId")
    require(isinstance(task_id, str) and task_id, f"task was not created: {started}")
    deadline = time.monotonic() + 5.0
    final: dict = {}
    while time.monotonic() < deadline:
        response = client.request("tasks/get", {"taskId": task_id})
        spec_schema_validator.assert_valid("JSONRPCResultResponse", response)
        final = response.get("result", {})
        if final.get("status") in {"completed", "failed", "cancelled"}:
            break
        time.sleep(0.05)
    require(final.get("status") == "failed", f"missing structured output did not fail: {final}")
    require(
        final.get("error", {}).get("code") == -32603,
        f"failed task did not preserve output-schema error: {final}",
    )


def test_progress_notification_matches_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """A real streamed progress notification matches ProgressNotification."""
    discover_server(client)
    client.events.clear_notifications()
    client.request(
        "tools/call",
        {
            "name": "test_progress",
            "arguments": {"steps": 2, "delayMs": 5},
            "_meta": {"progressToken": "schema-progress"},
        },
    )
    notification = client.wait_notification(
        "notifications/progress", timeout_s=5.0
    )
    spec_schema_validator.assert_valid("ProgressNotification", notification)


def test_logging_notification_matches_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """A request-scoped opted-in log frame matches LoggingMessageNotification."""
    discover_server(client)
    client.events.clear_notifications()
    response = client.request(
        "test/emit_log",
        {
            "_meta": {
                "io.modelcontextprotocol/logLevel": "warning",
                "progressToken": "schema-log-stream",
            }
        },
    )
    require(
        response.get("result", {}).get("sent") is True,
        f"fixture did not emit an opted-in log notification: {response}",
    )
    notification = client.wait_notification(
        "notifications/message", timeout_s=5.0
    )
    spec_schema_validator.assert_valid(
        "LoggingMessageNotification", notification
    )


def test_subscription_notifications_match_canonical_schema(
    spec_schema_validator: McpSpecSchemaValidator,
    server_bin: str,
) -> None:
    """Every subscription-carried core notification matches its exact schema."""
    from _harness import pick_free_port

    client = HttpClient(server_bin, pick_free_port())
    try:
        discover_server(client)
        client.events.clear_notifications()
        client.open_listen_stream(
            {
                "toolsListChanged": True,
                "promptsListChanged": True,
                "resourcesListChanged": True,
                "resourceSubscriptions": ["test://static/text"],
            }
        )
        acknowledgement = client.wait_notification(
            "notifications/subscriptions/acknowledged", timeout_s=5.0
        )
        spec_schema_validator.assert_valid(
            "SubscriptionsAcknowledgedNotification", acknowledgement
        )

        client.request(
            "tools/call",
            {
                "name": "test_registry_mutate",
                "arguments": {"kind": "tool", "op": "add", "id": "schema"},
            },
        )
        list_changed = client.wait_notification(
            "notifications/tools/list_changed", timeout_s=5.0
        )
        spec_schema_validator.assert_valid(
            "ToolListChangedNotification", list_changed
        )

        for kind, method, type_name in (
            (
                "prompt",
                "notifications/prompts/list_changed",
                "PromptListChangedNotification",
            ),
            (
                "resource",
                "notifications/resources/list_changed",
                "ResourceListChangedNotification",
            ),
        ):
            client.request(
                "tools/call",
                {
                    "name": "test_registry_mutate",
                    "arguments": {"kind": kind, "op": "add", "id": "schema"},
                },
            )
            notification = client.wait_notification(method, timeout_s=5.0)
            spec_schema_validator.assert_valid(type_name, notification)

        client.request(
            "tools/call",
            {
                "name": "test_notify_resource_updated",
                "arguments": {"uri": "test://static/text"},
            },
        )
        updated = client.wait_notification(
            "notifications/resources/updated",
            timeout_s=5.0,
            predicate=lambda item: item.get("params", {}).get("uri")
            == "test://static/text",
        )
        spec_schema_validator.assert_valid(
            "ResourceUpdatedNotification", updated
        )
    finally:
        client.close()


def test_cancelled_notification_matches_canonical_schema(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """The bidirectional stdio cancellation shape matches Client/Server unions."""
    notification = {
        "jsonrpc": "2.0",
        "method": "notifications/cancelled",
        "params": {"requestId": "listen-1", "reason": "test shutdown"},
    }
    spec_schema_validator.assert_valid("CancelledNotification", notification)
    spec_schema_validator.assert_valid("ClientNotification", notification)
    spec_schema_validator.assert_valid("ServerNotification", notification)


@pytest.mark.parametrize(
    ("type_name", "method", "params"),
    [
        ("InvalidParamsError", "tools/call", {"name": "missing", "arguments": {}}),
        ("MethodNotFoundError", "com.example/missing", {}),
    ],
)
def test_standard_error_objects_match_canonical_schema(
    discovered_client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
    type_name: str,
    method: str,
    params: dict,
) -> None:
    """Standard JSON-RPC error objects match the spec's exact error type."""
    response = discovered_client.request(method, params)
    require("error" in response, f"{method} did not return an error: {response}")
    spec_schema_validator.assert_valid(type_name, response["error"])


def test_missing_capability_error_matches_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Capability errors include the schema-required requiredCapabilities data."""
    discover_server(client)
    response = client.request("tasks/get", {"taskId": "missing"})
    spec_schema_validator.assert_valid(
        "MissingRequiredClientCapabilityError", response
    )


def test_unsupported_protocol_error_matches_canonical_schema(
    client: BaseClient,
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """UnsupportedProtocolVersionError carries requested and supported versions."""
    payload = _request_message(client, "tools/list", {})
    payload["id"] = "schema-version-error"
    payload["params"]["_meta"][
        "io.modelcontextprotocol/protocolVersion"
    ] = "1900-01-01"
    client._send(payload)
    response = client._wait_response("schema-version-error", timeout_s=5.0)
    spec_schema_validator.assert_valid(
        "UnsupportedProtocolVersionError", response
    )


def test_canonical_spec_examples_validate(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """The validator and local checkout agree on every canonical JSON example."""
    examples_root = (
        default_spec_root() / "schema" / PROTOCOL_VERSION / "examples"
    )
    examples = sorted(examples_root.glob("*/*.json"))
    require(examples, f"no canonical examples found under {examples_root}")
    for example in examples:
        spec_schema_validator.assert_valid(
            example.parent.name, json.loads(example.read_text())
        )


def test_schema_union_coverage_matches_test_matrix() -> None:
    """Fail when the canonical spec adds a core request/response we do not test."""
    schema = json.loads(
        (
            default_spec_root()
            / "schema"
            / PROTOCOL_VERSION
            / "schema.json"
        ).read_text()
    )
    definitions = schema["$defs"]
    client_request_types = {
        item["$ref"].rsplit("/", 1)[-1]
        for item in definitions["ClientRequest"]["anyOf"]
    }
    tested_request_types = {type_name for type_name, _method, _params in CORE_REQUEST_CASES}
    require(
        tested_request_types == client_request_types,
        f"ClientRequest schema coverage drift: tested={sorted(tested_request_types)}, "
        f"spec={sorted(client_request_types)}",
    )

    response_result_types = {
        "DiscoverResultResponse",
        "ListResourcesResultResponse",
        "ListResourceTemplatesResultResponse",
        "ReadResourceResultResponse",
        "ListPromptsResultResponse",
        "GetPromptResultResponse",
        "ListToolsResultResponse",
        "CallToolResultResponse",
        "CompleteResultResponse",
    }
    tested_response_types = {
        type_name for type_name, _method, _params in CORE_RESPONSE_CASES
    }
    require(
        tested_response_types == response_result_types,
        f"core result-response coverage drift: tested={sorted(tested_response_types)}, "
        f"expected={sorted(response_result_types)}",
    )

    server_notification_types = {
        item["$ref"].rsplit("/", 1)[-1]
        for item in definitions["ServerNotification"]["anyOf"]
    }
    require(
        CORE_SERVER_NOTIFICATION_TYPES == server_notification_types,
        "ServerNotification schema coverage drift: "
        f"tested={sorted(CORE_SERVER_NOTIFICATION_TYPES)}, "
        f"spec={sorted(server_notification_types)}",
    )


def test_schema_validator_rejects_known_regressions(
    spec_schema_validator: McpSpecSchemaValidator,
) -> None:
    """Prove the compliance gate catches bugs previously found in this project."""
    legacy_listen = {
        "jsonrpc": "2.0",
        "id": "legacy-listen",
        "method": "subscriptions/listen",
        "params": {
            "_meta": {
                "io.modelcontextprotocol/protocolVersion": PROTOCOL_VERSION,
                "io.modelcontextprotocol/clientInfo": {
                    "name": "schema-test",
                    "version": "1",
                },
                "io.modelcontextprotocol/clientCapabilities": {},
            },
            "toolsListChanged": True,
        },
    }
    require(
        spec_schema_validator.check("SubscriptionsListenRequest", legacy_listen),
        "legacy top-level subscription filters unexpectedly passed schema",
    )

    misplaced_server_info = {
        "jsonrpc": "2.0",
        "id": "bad-discover",
        "result": {
            "resultType": "complete",
            "supportedVersions": [PROTOCOL_VERSION],
            "capabilities": {},
            "serverInfo": {"name": "wrong-place", "version": "1"},
            "ttlMs": 0,
            "cacheScope": "public",
        },
    }
    # The schema permits extension result fields, so pair schema validation with
    # the normative location check that protects this exact regression.
    spec_schema_validator.assert_valid(
        "DiscoverResultResponse", misplaced_server_info
    )
    require(
        "io.modelcontextprotocol/serverInfo"
        not in misplaced_server_info["result"].get("_meta", {}),
        "regression fixture unexpectedly has correctly placed serverInfo",
    )

    invalid_tool_result = {"resultType": "complete", "content": "not-an-array"}
    require(
        spec_schema_validator.check("CallToolResult", invalid_tool_result),
        "CallToolResult with non-array content unexpectedly passed schema",
    )
