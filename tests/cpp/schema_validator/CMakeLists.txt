# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(testSchemaValidator)

# Standalone tool that validates JSON-RPC traffic against the canonical MCP
# schema (schema/<rev>/schema.json). Used by the schema-compliance Python
# suite.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Add libCppMcp only when configured standalone; the repo root already provides
# the CppMcp target.
if(NOT TARGET CppMcp)
    add_subdirectory(
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
        ${CMAKE_CURRENT_BINARY_DIR}/libCppMcp
    )
endif()

add_executable(mcp_schema_validator
    src/main.cpp
)

target_link_libraries(mcp_schema_validator PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# fixture still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(mcp_schema_validator)
endif()

# Reaches libCppMcp's private JSON Schema validator internals.
target_include_directories(mcp_schema_validator PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
)

install(TARGETS mcp_schema_validator DESTINATION bin)
