# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Architecture guards for reusable-library source and diagnostics."""

from __future__ import annotations

import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
LIBRARY_ROOT = ROOT / "libCppMcp"
DOCUMENTATION_FILES = [
    ROOT / "README.md",
    ROOT / "Todo.md",
    ROOT / "examples" / "README.md",
    *sorted((ROOT / "docs").rglob("*.md")),
]


def _library_sources() -> dict[Path, str]:
    return {
        path: path.read_text(encoding="utf-8")
        for path in LIBRARY_ROOT.rglob("*")
        if path.suffix in {".cc", ".cpp", ".h", ".hpp"}
    }

def test_builtin_transports_use_generic_lifecycle_logging() -> None:
    """Prevent transport logs from claiming an application-specific identity."""

    stdio_source = (
        LIBRARY_ROOT / "src" / "server" / "Transport" / "StdioTransport.cpp"
    ).read_text(encoding="utf-8")
    http_source = (
        LIBRARY_ROOT / "src" / "server" / "Transport" / "PocoTransport.cpp"
    ).read_text(encoding="utf-8")

    assert "std::cerr" not in stdio_source
    assert "Stdio transport started" in stdio_source
    assert "Streamable HTTP transport started" in http_source
    assert http_source.index("server_->start();") < http_source.index(
        "Streamable HTTP transport started"
    )


def test_internal_diagnostics_do_not_serialize_protocol_payloads() -> None:
    """Keep request arguments, results, and credentials out of stderr logs."""

    sources = _library_sources()
    logger_header = sources[LIBRARY_ROOT / "private" / "server" / "Logger.h"]
    assert "logRequest" not in logger_header
    assert "logResponse" not in logger_header

    for path, source in sources.items():
        if path == LIBRARY_ROOT / "src" / "server" / "Logger.cpp":
            continue
        assert not re.search(
            r"Logger::logEvent\s*\([^;]*dumpCompact\s*\(",
            source,
            flags=re.DOTALL,
        ), path
        assert not re.search(
            r"Logger::logEvent\s*\([^;]*\+\s*"
            r"(payload|params|response|result)\b",
            source,
            flags=re.DOTALL,
        ), path


def test_server_wire_errors_do_not_expose_exception_text() -> None:
    """Application exception details belong neither in MCP errors nor logs."""

    server_sources = {
        path: source
        for path, source in _library_sources().items()
        if "/src/server/" in path.as_posix()
    }
    allowed = {
        LIBRARY_ROOT / "src" / "server" / "Rpc" / "JsonSchemaValidator.cpp",
        LIBRARY_ROOT / "src" / "server" / "Transport" / "JwksCache.cpp",
    }
    for path, source in server_sources.items():
        if path in allowed:
            continue
        assert ".what()" not in source, path


def test_public_doxygen_declares_top_level_namespaces() -> None:
    """Keep all public API families visible in the user namespace index."""

    declarations = {
        "CppMcp": LIBRARY_ROOT / "include" / "common" / "MCPDefines.h",
        "CppMcpClient": LIBRARY_ROOT / "include" / "client" / "ClientEvent.h",
        "CppMcpServer": LIBRARY_ROOT / "include" / "server" / "MCPServer.h",
    }
    for namespace, header in declarations.items():
        source = header.read_text(encoding="utf-8")
        assert f"@namespace {namespace}" in source, header
        assert re.search(rf"\bnamespace\s+{namespace}\s*\{{", source), header


def test_neutral_protocol_model_header_has_no_json_library_dependency() -> None:
    """Keep the first JSON-neutral public boundary standard-library-only."""

    header = LIBRARY_ROOT / "include" / "common" / "MCPTypes.h"
    source = header.read_text(encoding="utf-8")
    assert "jsoncons" not in source
    assert "#include <json" not in source
    assert '#include "common/MCPJson.h"' not in source
    assert "#include <variant>" in source
    assert "JsonValue" not in source
    assert "JsonObject" not in source
    for model in (
        "RequestId",
        "ProgressToken",
        "ClientCapabilities",
        "ServerCapabilities",
        "ContentBlock",
        "CallToolResult",
        "GetPromptResult",
        "ReadResourceResult",
    ):
        assert re.search(rf"\b(struct|enum class)\s+{model}\b", source), model

    defines = (
        LIBRARY_ROOT / "include" / "common" / "MCPDefines.h"
    ).read_text(encoding="utf-8")
    assert "jsoncons" not in defines
    assert "#include <json" not in defines
    assert '#include "common/MCPJson.h"' not in defines
    assert "isValidClientCapabilities" not in defines


def test_every_public_header_is_json_library_neutral() -> None:
    """No installed declaration may expose the internal JSON implementation."""

    public_headers = sorted((LIBRARY_ROOT / "include").rglob("*.h"))
    assert public_headers
    for header in public_headers:
        source = header.read_text(encoding="utf-8")
        assert "jsoncons" not in source, header
        assert '#include "common/MCPJson.h"' not in source, header
        assert '#include "private/common/MCPJson.h"' not in source, header
        assert "#include <jsoncons" not in source, header

    assert not (LIBRARY_ROOT / "include" / "common" / "MCPJson.h").exists()
    assert (LIBRARY_ROOT / "private" / "common" / "MCPJson.h").is_file()


def test_public_open_json_uses_named_strings_without_wrappers() -> None:
    """Expose open JSON directly as strings with explicit object/value names."""

    first_party = [
        *sorted(LIBRARY_ROOT.rglob("*.h")),
        *sorted(LIBRARY_ROOT.rglob("*.cpp")),
        *sorted((ROOT / "examples").rglob("*.h")),
        *sorted((ROOT / "examples").rglob("*.cpp")),
        *sorted((ROOT / "tests" / "cpp").rglob("*.h")),
        *sorted((ROOT / "tests" / "cpp").rglob("*.cpp")),
    ]
    combined = "\n".join(path.read_text(encoding="utf-8") for path in first_party)
    for retired in (
        "CppMcp::JsonObject",
        "CppMcp::JsonValue",
        "jsonObjectToJson",
        "jsonValueToJson",
        "jsonObjectFromJson",
        "jsonValueFromJson",
    ):
        assert retired not in combined, retired

    types = (LIBRARY_ROOT / "include" / "common" / "MCPTypes.h").read_text(
        encoding="utf-8"
    )
    mrtr = (LIBRARY_ROOT / "include" / "common" / "MRTR.h").read_text(
        encoding="utf-8"
    )
    client = (LIBRARY_ROOT / "include" / "client" / "MCPClient.h").read_text(
        encoding="utf-8"
    )
    event = (LIBRARY_ROOT / "include" / "client" / "ClientEvent.h").read_text(
        encoding="utf-8"
    )
    tool = (LIBRARY_ROOT / "include" / "server" / "Rpc" / "Tool.h").read_text(
        encoding="utf-8"
    )
    auth = (
        LIBRARY_ROOT / "include" / "server" / "Transport" / "MCPOAuth.h"
    ).read_text(encoding="utf-8")

    assert "structuredContent_jsonval" in types
    assert "meta_jsonObj" in types
    assert "inputResponses_jsonObj" in types
    assert "params_jsonObj" in mrtr
    assert "requestedSchema_jsonObj" in mrtr
    assert "const std::string &params_jsonObj" in client
    assert "const std::string &arguments_jsonObj" in client
    assert "data_jsonval" in event
    assert "inputSchema_jsonObj" in tool
    assert "outputSchema_jsonObj" in tool
    assert "payload_jsonval" in auth
    assert "claims_jsonObj" in auth


def test_example_tool_callbacks_name_serialized_arguments_explicitly() -> None:
    """Keep tutorial callback names clear about serialized object input."""

    example_sources = [
        *sorted((ROOT / "examples").rglob("*.h")),
        *sorted((ROOT / "examples").rglob("*.cpp")),
    ]
    assert example_sources
    stale_signature = re.compile(r"const\s+std::string\s*&\s*arguments\b")
    for source_path in example_sources:
        source = source_path.read_text(encoding="utf-8")
        assert stale_signature.search(source) is None, source_path

    math_headers = sorted(
        (ROOT / "examples" / "math3d" / "server" / "include").glob("*Tool.h")
    )
    assert len(math_headers) == 5
    for header in math_headers:
        source = header.read_text(encoding="utf-8")
        assert "const std::string &arguments_jsonObj" in source, header
        assert "@param arguments_jsonObj" in source, header


def test_installed_cmake_package_does_not_expose_jsoncons() -> None:
    """Keep jsoncons build-only and out of downstream package metadata."""

    package_template = (
        LIBRARY_ROOT / "cmake" / "CppMcpConfig.cmake.in"
    ).read_text(encoding="utf-8")
    cmake = (LIBRARY_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    package_check = (ROOT / "scripts" / "check_package.sh").read_text(
        encoding="utf-8"
    )

    assert "find_dependency(jsoncons" not in package_template
    assert "target_link_libraries(CppMcp PUBLIC jsoncons" not in cmake
    assert "target_link_libraries(CppMcp PRIVATE jsoncons" not in cmake
    assert "share/cmake/jsoncons" not in package_check.split(
        "CONFIGURE_ARGS=(", 1
    )[1]
    assert "private jsoncons headers or CMake metadata leaked" in package_check
    assert "packaged POCO JSON dependency is missing" in package_check
    build_platform = (ROOT / "scripts" / "build_platform.sh").read_text(
        encoding="utf-8"
    )
    assert "packaged POCO metadata is not relocatable" in build_platform


def test_examples_prove_json_library_choice_is_application_owned() -> None:
    """Keep one alternate-library example and one JSON-free example compiling."""

    math_client = (
        ROOT / "examples" / "math3d" / "client" / "src" / "main.cpp"
    ).read_text(encoding="utf-8")
    math_cmake = (
        ROOT / "examples" / "math3d" / "client" / "CMakeLists.txt"
    ).read_text(encoding="utf-8")
    console_client = (
        ROOT / "examples" / "console" / "client" / "src" / "main.cpp"
    ).read_text(encoding="utf-8")
    console_cmake = (
        ROOT / "examples" / "console" / "client" / "CMakeLists.txt"
    ).read_text(encoding="utf-8")

    assert "#include <Poco/JSON/Object.h>" in math_client
    assert "Poco::JSON::Parser" in math_client
    assert "return stringify(value);" in math_client
    assert "jsoncons" not in math_client
    assert "Poco::JSON" in math_cmake
    assert "jsoncons::jsoncons" not in math_cmake

    assert "jsoncons" not in console_client
    assert "Poco/JSON" not in console_client
    assert "nlohmann" not in console_client
    assert "jsoncons::jsoncons" not in console_cmake
    assert "Poco::JSON" not in console_cmake


def test_server_helper_surface_remains_focused_and_json_neutral() -> None:
    """Keep server helpers optional, declaration-only, and application-facing."""

    helper_root = LIBRARY_ROOT / "include" / "server" / "helper"
    expected = {
        "CompletionHelper.h",
        "InputContextHelper.h",
        "PromptHelper.h",
        "ResourceHelper.h",
        "ToolHelper.h",
    }
    assert {path.name for path in helper_root.glob("*.h")} == expected

    combined = ""
    for header in sorted(helper_root.glob("*.h")):
        source = header.read_text(encoding="utf-8")
        combined += source
        assert "jsoncons" not in source, header
        assert "private/" not in source, header

    assert "std::string objectSchemaJsonObj(" in combined
    assert "std::string emptyObjectSchemaJsonObj();" in combined
    assert "samplingResponse(" in combined
    assert "GetPromptResult textResult(" in combined
    assert "ReadResourceResult textResult(" in combined
    assert "CompletionResult prefixMatches(" in combined
    assert "CppMcp::kMaxCompletionValues" in combined

    notes = "\n".join(
        path.read_text(encoding="utf-8")
        for path in sorted((ROOT / "examples" / "notes" / "server" / "src").glob("*.cpp"))
    )
    for helper in (
        "CompletionHelper",
        "InputContextHelper",
        "PromptHelper",
        "ResourceHelper",
        "ToolHelper",
    ):
        assert helper in notes


def test_shared_json_helper_is_available_to_client_and_server() -> None:
    """Keep serialized-object access in common rather than a side-specific API."""

    shared_header = (
        LIBRARY_ROOT / "include" / "common" / "helper" / "JsonHelper.h"
    )
    shared_source = (
        LIBRARY_ROOT / "src" / "common" / "helper" / "JsonHelper.cpp"
    )
    assert shared_header.is_file()
    assert shared_source.is_file()
    assert not (
        LIBRARY_ROOT / "include" / "server" / "helper" / "JsonHelper.h"
    ).exists()
    assert not (
        LIBRARY_ROOT / "src" / "server" / "helper" / "JsonHelper.cpp"
    ).exists()

    header = shared_header.read_text(encoding="utf-8")
    source = shared_source.read_text(encoding="utf-8")
    assert "namespace CppMcp {" in header
    assert "namespace JsonHelper {" in header
    assert "std::optional<std::string> memberJsonVal(" in header
    assert "std::optional<std::vector<std::string>> stringArrayMember(" in header
    assert "jsoncons" not in header
    assert "private/" not in header
    assert '#include "common/helper/JsonHelper.h"' in source

    client_tests = (
        ROOT / "tests" / "cpp" / "client_fixture" / "src" / "HelperTests.cpp"
    ).read_text(encoding="utf-8")
    server_tests = (
        ROOT / "tests" / "cpp" / "server_fixture" / "src" / "ServerHelperTests.cpp"
    ).read_text(encoding="utf-8")
    assert '#include "common/helper/JsonHelper.h"' in client_tests
    assert '#include "common/helper/JsonHelper.h"' in server_tests
    assert "CppMcp::JsonHelper::booleanMember" in client_tests
    assert "CppMcp::JsonHelper::stringMember" in server_tests


def test_server_helpers_own_no_global_tool_side_table() -> None:
    """Keep immutable parsed Tool state in registered Tool definitions."""

    tool_source = (
        LIBRARY_ROOT / "src" / "server" / "Rpc" / "Tool.cpp"
    ).read_text(encoding="utf-8")
    registry_source = (
        LIBRARY_ROOT / "src" / "server" / "Handler" / "ToolsRegistry.cpp"
    ).read_text(encoding="utf-8")
    schema_header = (
        LIBRARY_ROOT / "private" / "server" / "Rpc" / "ToolSchema.h"
    ).read_text(encoding="utf-8")

    assert "tool_schema_caches" not in tool_source
    assert "std::map<const Tool *" not in tool_source
    assert "registerToolSchemaCache" not in tool_source
    assert "parseToolInputSchema(tool->getInputSchemaJsonObj())" in registry_source
    assert "parseToolOutputSchema(tool->getOutputSchemaJsonObj())" in registry_source
    assert "parseToolInputSchema(" in schema_header
    assert "parseToolOutputSchema(" in schema_header


def test_server_helper_tutorial_has_a_compiled_package_consumer() -> None:
    """Keep canonical helper snippets compiled against the installed package."""

    tutorial = (
        ROOT
        / "tests"
        / "cpp"
        / "package_consumer"
        / "main.cpp"
    ).read_text(encoding="utf-8")

    assert "serverHelperTutorialSnippetsCompile" in tutorial
    assert "ToolHelper::objectSchemaJsonObj" in tutorial
    assert "JsonHelper::stringArrayMember" in tutorial
    assert "PromptHelper::textResult" in tutorial
    assert "ResourceHelper::textResult" in tutorial
    assert "CompletionHelper::prefixMatches" in tutorial
    assert "InputContextHelper::rootsResponse" in tutorial


def test_math3d_server_keeps_one_tool_per_file() -> None:
    """Keep the Math3D example readable as a one-Tool-per-file reference."""

    root = ROOT / "examples" / "math3d" / "server"
    tool_names = (
        "AddNumbersTool",
        "MultiplyNumbersTool",
        "MultiplyMatrices4x4Tool",
        "TransformVectorTool",
        "MultiplyLargeMatricesTool",
    )
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    main = (root / "src" / "main.cpp").read_text(encoding="utf-8")

    assert not (root / "include" / "MathTools.h").exists()
    assert not (root / "src" / "MathTools.cpp").exists()
    for tool_name in tool_names:
        header = root / "include" / f"{tool_name}.h"
        source = root / "src" / f"{tool_name}.cpp"
        assert header.is_file(), header
        assert source.is_file(), source
        header_text = header.read_text(encoding="utf-8")
        source_text = source.read_text(encoding="utf-8")
        assert header_text.count(f"class {tool_name} final") == 1
        assert f'#include "{tool_name}.h"' in source_text
        assert f"src/{tool_name}.cpp" in cmake
        assert f'#include "{tool_name}.h"' in main

    assert not (root / "src" / "MathToolSupport.h").exists()
    assert not (root / "src" / "MathToolSupport.cpp").exists()
    assert "MathToolSupport" not in cmake
    for tool_name in tool_names:
        source = (root / "src" / f"{tool_name}.cpp").read_text(
            encoding="utf-8"
        )
        assert "MathToolSupport" not in source, tool_name
        assert "params.inputSchema_jsonObj" in source, tool_name
        assert "params.outputSchema_jsonObj" in source, tool_name


def test_examples_show_helper_and_raw_json_alternatives() -> None:
    """Keep examples educational without adding runtime wrapper layers."""

    notes_tools = (
        ROOT / "examples" / "notes" / "server" / "src" / "NoteTools.cpp"
    ).read_text(encoding="utf-8")
    notes_prompts = (
        ROOT / "examples" / "notes" / "server" / "src" / "NotePrompts.cpp"
    ).read_text(encoding="utf-8")
    shell_close = (
        ROOT / "examples" / "bash_shell" / "server" / "src" / "ShellCloseTool.cpp"
    ).read_text(encoding="utf-8")
    math_add = (
        ROOT / "examples" / "math3d" / "server" / "src" / "AddNumbersTool.cpp"
    ).read_text(encoding="utf-8")
    math_matrix = (
        ROOT
        / "examples"
        / "math3d"
        / "server"
        / "src"
        / "MultiplyMatrices4x4Tool.cpp"
    ).read_text(encoding="utf-8")
    console_client = (
        ROOT / "examples" / "console" / "client" / "src" / "main.cpp"
    ).read_text(encoding="utf-8")
    math_client = (
        ROOT / "examples" / "math3d" / "client" / "src" / "main.cpp"
    ).read_text(encoding="utf-8")

    assert "ToolHelper emits this equivalent raw JSON" in notes_tools
    assert "Raw-parser alternative" in notes_tools
    assert "Equivalent without PromptHelper" in notes_prompts
    assert "For prefix \"b\" this serializes to" in notes_prompts
    assert "Equivalent ToolHelper construction" in shell_close
    assert "CppMcp::JsonHelper::stringMember" in shell_close
    assert "CppMcpServer::ToolHelper::objectSchemaJsonObj" in math_add
    assert "CppMcp::JsonHelper::numberMember" in math_add
    assert "ToolHelper intentionally does not model nested array item schemas" in (
        math_matrix
    )
    assert "Raw alternative: event.data_jsonval" in console_client
    assert "CppMcp::JsonHelper::numberMember" in math_client


def test_cross_dependencies_include_alternate_example_json_library() -> None:
    """Cross packages must provide the POCO JSON library used by Math3D."""

    dependencies = (ROOT / "scripts" / "build_dependencies.sh").read_text(
        encoding="utf-8"
    )

    assert "-DENABLE_JSON=ON" in dependencies
    assert 'lib/libPocoJSON.a"' in dependencies
    assert r'r"^[ \t]*find_dependency\(Poco([A-Za-z0-9_]+)\)$"' in dependencies


def test_immutable_public_configuration_remains_json_library_neutral() -> None:
    """Prevent legacy construction-time jsoncons fields from returning."""

    client = (
        LIBRARY_ROOT / "include" / "client" / "MCPClient.h"
    ).read_text(encoding="utf-8")
    server = (
        LIBRARY_ROOT / "include" / "server" / "MCPServer.h"
    ).read_text(encoding="utf-8")
    rpc_base = (
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "RpcBase.h"
    ).read_text(encoding="utf-8")
    tool = (
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Tool.h"
    ).read_text(encoding="utf-8")

    assert "clientName" not in client
    assert "clientVersion" not in client
    assert "CppMcp::Implementation implementation;" in client
    assert "CppMcp::ClientCapabilities capabilities;" in client

    assert "CppMcp::Implementation implementation;" in server
    assert "jsoncons::json icons" not in server
    assert "std::string value_jsonObj" in server

    assert "std::vector<CppMcp::Icon> icons;" in rpc_base
    assert "std::optional<std::string> meta_jsonObj;" in rpc_base
    assert "jsoncons::json icons" not in rpc_base
    assert "jsoncons::json meta" not in rpc_base

    assert 'std::string inputSchema_jsonObj = "{}";' in tool
    assert "std::optional<std::string> outputSchema_jsonObj;" in tool
    assert "jsoncons::json inputSchema" not in tool
    assert "jsoncons::json outputSchema" not in tool


def test_normal_client_api_and_event_helpers_remain_json_library_neutral() -> None:
    """Lock the Phase 5 client boundary to neutral owned public values."""

    client_headers = [
        LIBRARY_ROOT / "include" / "client" / "MCPClient.h",
        LIBRARY_ROOT / "include" / "client" / "ClientEvent.h",
        *sorted((LIBRARY_ROOT / "include" / "client" / "helper").glob("*.h")),
    ]
    combined = "\n".join(
        header.read_text(encoding="utf-8") for header in client_headers
    )
    for header in client_headers:
        source = header.read_text(encoding="utf-8")
        assert "jsoncons" not in source, header
        assert '#include "common/MCPJson.h"' not in source, header

    client = client_headers[0].read_text(encoding="utf-8")
    event = client_headers[1].read_text(encoding="utf-8")
    assert "const std::string &params_jsonObj" in client
    assert "const CppMcp::CompletionReference &reference" in client
    assert "const CppMcp::SubscriptionFilter &notification_filter" in client
    assert 'std::string data_jsonval = "null";' in event
    assert "inputRequest" not in event

    assert "std::optional<CppMcp::DiscoveryResult>" in combined
    assert "std::optional<CppMcp::ListToolsResult>" in combined
    assert "std::optional<CppMcp::CallToolResult>" in combined
    assert "std::optional<CppMcp::Task>" in combined
    assert "const jsoncons::json *" not in combined
    assert "jsoncons::json &" not in combined


def test_mrtr_and_authentication_public_models_are_json_library_neutral() -> None:
    """Lock the Phase 6 MRTR and authentication callback boundary."""

    mrtr = (
        LIBRARY_ROOT / "include" / "common" / "MRTR.h"
    ).read_text(encoding="utf-8")
    auth = (
        LIBRARY_ROOT / "include" / "server" / "Transport" / "MCPOAuth.h"
    ).read_text(encoding="utf-8")
    client = (
        LIBRARY_ROOT / "include" / "client" / "MCPClient.h"
    ).read_text(encoding="utf-8")
    input_helper = (
        LIBRARY_ROOT
        / "include"
        / "client"
        / "helper"
        / "InputRequestEventHelper.h"
    ).read_text(encoding="utf-8")

    for source in (mrtr, auth):
        assert "jsoncons" not in source
        assert '#include "common/MCPJson.h"' not in source

    assert "std::variant<CreateMessageRequest, ElicitRequest," in mrtr
    assert "std::variant<CreateMessageResult, ElicitResult," in mrtr
    assert "std::map<std::string, InputRequest> inputRequests;" in mrtr
    assert "std::optional<std::string> params_jsonObj;" in mrtr
    assert "struct Task {" in mrtr
    assert "std::map<std::string, InputRequest> inputRequests;" in mrtr
    assert "std::optional<CppMcp::RequestId> json_rpc_id;" in auth
    assert 'std::string claims_jsonObj = "{}";' in auth
    assert "std::vector<std::string> granted_scopes;" in auth
    assert "std::optional<std::string> data_jsonval;" in auth
    assert "const CppMcp::InputResponse &response" in client
    assert "std::map<std::string, CppMcp::InputResponse>" in client
    assert "std::optional<CppMcp::InputRequest> inputRequest" in input_helper


def test_custom_transport_public_boundaries_are_json_library_neutral() -> None:
    """Lock the Phase 7 client/server custom transport wire contract."""

    client_transport = (
        LIBRARY_ROOT / "include" / "client" / "Transport" / "Transport.h"
    ).read_text(encoding="utf-8")
    server_transport = (
        LIBRARY_ROOT / "include" / "server" / "Transport" / "Transport.h"
    ).read_text(encoding="utf-8")

    for source in (client_transport, server_transport):
        assert "jsoncons" not in source
        assert '#include "common/MCPJson.h"' not in source
        assert "std::string_view" in source

    assert (
        "virtual SendResult sendMessage(std::string_view message_jsonObj)"
        in client_transport
    )
    assert "const CppMcp::RequestId &request_id" in client_transport
    assert "std::vector<CppMcp::ToolDefinition>" in client_transport
    assert "std::string_view message_jsonObj" in client_transport

    assert "virtual bool sendMessage(std::string_view stream_key," in server_transport
    assert "std::string_view request_jsonObj" in server_transport
    assert "std::optional<std::string> request_jsonObj;" in server_transport
    assert "std::optional<std::string> denial_jsonObj;" in server_transport


def test_server_execution_callbacks_remain_typed_and_json_neutral() -> None:
    """Prevent raw JSON callback signatures and legacy context fields."""

    tool = (
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Tool.h"
    ).read_text(encoding="utf-8")
    prompt = (
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Prompt.h"
    ).read_text(encoding="utf-8")
    resource = (
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Resource.h"
    ).read_text(encoding="utf-8")
    types = (
        LIBRARY_ROOT / "include" / "common" / "MCPTypes.h"
    ).read_text(encoding="utf-8")

    assert "virtual jsoncons::json execute" not in tool
    assert "CppMcp::CallToolResult" in tool
    assert "const std::string &arguments_jsonObj" in tool
    assert "const CppMcp::RequestId &request_id" in tool

    assert "virtual jsoncons::json get" not in prompt
    assert "CppMcp::GetPromptResult" in prompt
    assert "std::map<std::string, std::string>" in prompt

    assert "virtual jsoncons::json read" not in resource
    assert "CppMcp::ReadResourceResult" in resource

    for field in (
        "std::optional<RequestId> requestId;",
        "std::optional<ProgressToken> progressToken;",
        "std::map<std::string, std::string> inputResponses_jsonObj;",
    ):
        assert field in types
    assert "jsoncons" not in types
    assert "jsoncons::json arguments" not in types
    assert "jsoncons::json request_id" not in types


def test_remaining_server_extension_headers_are_json_library_neutral() -> None:
    """Keep Phase 4 server extension points independent of the internal DOM."""

    headers = [
        LIBRARY_ROOT / "include" / "server" / "Handler" / "MethodHandler.h",
        LIBRARY_ROOT / "include" / "server" / "Handler" / "RequestContext.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "CompletionProvider.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Prompt.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Resource.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "ResourceProvider.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "ResourceTemplate.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "RpcBase.h",
        LIBRARY_ROOT / "include" / "server" / "Rpc" / "Tool.h",
        LIBRARY_ROOT / "include" / "server" / "RateLimiter.h",
        LIBRARY_ROOT / "include" / "server" / "RateLimitTypes.h",
    ]
    for header in headers:
        source = header.read_text(encoding="utf-8")
        assert "jsoncons" not in source, header
        assert '#include "common/MCPJson.h"' not in source, header

    completion = headers[2].read_text(encoding="utf-8")
    template = headers[6].read_text(encoding="utf-8")
    method_handler = headers[0].read_text(encoding="utf-8")
    request_context = headers[1].read_text(encoding="utf-8")
    assert "CppMcp::CompletionResult complete(" in completion
    assert "std::map<std::string, std::string>" in completion
    assert "expandUri" not in template
    assert "std::variant<std::string, CppMcp::JsonRpcError>" in method_handler
    assert "std::optional<CppMcp::RequestId> requestId;" in request_context
    assert "CppMcp::ClientCapabilities clientCapabilities;" in request_context
    assert (
        "std::map<std::string, std::string> additionalMeta_jsonval;"
        in request_context
    )


def test_tool_runtime_reuses_registered_immutable_definition() -> None:
    """Prevent neutral Tool schema text from being reparsed on hot paths."""

    definition = (
        LIBRARY_ROOT / "private" / "server" / "Rpc" / "ToolDefinition.h"
    ).read_text(encoding="utf-8")
    registry = (
        LIBRARY_ROOT / "src" / "server" / "Handler" / "ToolsRegistry.cpp"
    ).read_text(encoding="utf-8")
    tools_handler = (
        LIBRARY_ROOT / "src" / "server" / "Handler" / "ToolsHandler.cpp"
    ).read_text(encoding="utf-8")
    task_handler = (
        LIBRARY_ROOT / "src" / "server" / "Handler" / "ToolsTaskHandler.cpp"
    ).read_text(encoding="utf-8")
    http_transport = (
        LIBRARY_ROOT / "src" / "server" / "Transport" / "PocoTransport.cpp"
    ).read_text(encoding="utf-8")

    assert "struct ToolDefinition" in definition
    assert "jsoncons::json inputSchema" in definition
    assert "jsoncons::json outputSchema" in definition
    assert "parseToolInputSchema(tool->getInputSchemaJsonObj())" in registry
    assert "parseToolOutputSchema(tool->getOutputSchemaJsonObj())" in registry
    assert "collectMcpHeaderParamSpecs(definition->inputSchema)" in registry
    assert "definition->inputSchema" in tools_handler
    assert "definition->outputSchema" in tools_handler
    assert "definition->outputSchema" in task_handler
    assert "runtime->toolHeaderSpecs(tool_name)" in http_transport
    for source in (tools_handler, task_handler, http_transport):
        assert "toolInputSchemaToJson" not in source
        assert "toolOutputSchemaToJson" not in source


def test_markdown_links_and_fences_are_well_formed() -> None:
    """Reject stale relative links and unterminated fenced examples."""

    broken_links: list[tuple[Path, str]] = []
    for source in DOCUMENTATION_FILES:
        text = source.read_text(encoding="utf-8")
        fences = sum(1 for line in text.splitlines() if line.startswith("```"))
        assert fences % 2 == 0, source

        prose = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
        for match in re.finditer(r"(?<!!)\[[^\]\n]+\]\(([^)\n]+)\)", prose):
            target = match.group(1).strip().split("#", 1)[0]
            if not target or re.match(r"^[A-Za-z][A-Za-z0-9+.-]*:", target):
                continue
            if not (source.parent / target).resolve().exists():
                broken_links.append((source, target))
    assert not broken_links, broken_links


def test_tutorial_cacheable_result_examples_include_required_hints() -> None:
    """Keep complete MCP 2026-07-28 cacheable examples schema-shaped."""

    expected_examples = {
        ROOT / "docs" / "client" / "user" / "01_mcp_client_concepts.md": {
            "tools"
        },
        ROOT / "docs" / "client" / "user" / "02_first_client.md": {
            "supportedVersions"
        },
        ROOT / "docs" / "client" / "user" / "05_calling_server_features.md": {
            "tools",
            "contents",
        },
        ROOT / "docs" / "server" / "user" / "02_getting_started_server.md": {
            "supportedVersions"
        },
        ROOT
        / "docs"
        / "server"
        / "user"
        / "04_resources_providers_templates.md": {"resources"},
    }
    for source, expected_members in expected_examples.items():
        text = source.read_text(encoding="utf-8")
        validated_members: set[str] = set()
        for match in re.finditer(r"```json\s*\n(.*?)```", text, re.DOTALL):
            try:
                example = json.loads(match.group(1))
            except json.JSONDecodeError:
                continue
            if not isinstance(example, dict):
                continue
            result = example.get("result")
            if not isinstance(result, dict):
                continue
            matched_members = expected_members.intersection(result)
            if not matched_members:
                continue
            assert isinstance(result.get("ttlMs"), int), source
            assert result["ttlMs"] >= 0, source
            assert result.get("cacheScope") in {"public", "private"}, source
            validated_members.update(matched_members)
        assert validated_members == expected_members, source


def test_documentation_is_portable_and_uses_current_helper_model() -> None:
    """Avoid workstation paths and stale helper-class architecture wording."""

    for source in DOCUMENTATION_FILES:
        text = source.read_text(encoding="utf-8")
        assert "/Users/bytedance/" not in text, source
        assert "helper classes" not in text.lower(), source
        assert "static helper classes" not in text.lower(), source


def test_project_version_copies_match_canonical_manifest() -> None:
    """Keep CMake, Doxygen, and vcpkg release metadata synchronized."""

    manifest = (ROOT / "cmake" / "CppMcpVersion.cmake").read_text(
        encoding="utf-8"
    )
    match = re.search(r'set\(CPPMCP_VERSION "([^"]+)"\)', manifest)
    assert match is not None
    version = match.group(1)

    # PROJECT_NUMBER is intentionally empty in the Doxyfile; generate_doxygen.sh
    # injects it from the canonical CppMcpVersion.cmake so it cannot drift.
    doxyfile = (ROOT / "Doxyfile").read_text(encoding="utf-8")
    assert re.search(
        r'^PROJECT_NUMBER\s*=\s*$',
        doxyfile,
        flags=re.MULTILINE,
    )
    generate_doxygen = (ROOT / "generate_doxygen.sh").read_text(
        encoding="utf-8"
    )
    assert "CppMcpVersion.cmake" in generate_doxygen
    assert 'PROJECT_NUMBER = "${CPPMCP_VERSION}"' in generate_doxygen
    contributor_doxyfile = (ROOT / "Doxyfile.contributor").read_text(
        encoding="utf-8"
    )
    assert "AUTOLINK_SUPPORT          = NO" in contributor_doxyfile
    assert "SOURCE_BROWSER            = NO" in contributor_doxyfile
    assert "VERBATIM_HEADERS          = NO" in contributor_doxyfile
    assert "REFERENCED_BY_RELATION    = NO" in contributor_doxyfile
    assert "REFERENCES_RELATION       = NO" in contributor_doxyfile
    assert "REFERENCES_LINK_SOURCE    = NO" in contributor_doxyfile
    vcpkg = json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))
    assert vcpkg["version-string"] == version
