# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(testMcpClient)

# Client test fixture: drives MCPClient (selftests, restart/concurrency, event
# helpers) and doubles as the stdio integration driver. Add a suite by dropping
# a src/*.cpp file and listing it below.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build libCppMcp as part of this project when this fixture is configured
# standalone. The repo root CMakeLists already adds the target, so guard to avoid
# duplicate target errors.
if(NOT TARGET CppMcp)
    add_subdirectory(
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
        ${CMAKE_CURRENT_BINARY_DIR}/libCppMcp
    )
endif()

add_executable(mcp_test_client
    src/ClientCoreTests.cpp
    src/HelperTests.cpp
    src/TypeModelTests.cpp
    src/main.cpp
)

target_link_libraries(mcp_test_client PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# fixture still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(mcp_test_client)
endif()

# Add libCppMcp's root to the include path so tests may reach private/**
# headers to exercise internals directly.
target_include_directories(mcp_test_client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
)

install(TARGETS mcp_test_client DESTINATION bin)
