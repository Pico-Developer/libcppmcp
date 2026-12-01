# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(mcp_test_server)

# Server test fixture: a full MCP server exercising every surface, driven by
# the Python suite and the stdio integration CTest. Add a new fixture Tool/
# Resource/etc. by dropping a src/*.cpp file and listing it below.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build libCppMcp as part of this project so we can link against the
# `CppMcp` static library target.
#
# Note: when building from the repo root CMakeLists, libCppMcp is already
# added, so guard to avoid duplicate target errors.
if(NOT TARGET CppMcp)
    add_subdirectory(
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
        ${CMAKE_CURRENT_BINARY_DIR}/libCppMcp
    )
endif()

add_executable(mcp_test_server
    src/ServerHelperTests.cpp
    src/ServerSelfTests.cpp
    src/TestCompletion.cpp
    src/TestMethodHandler.cpp
    src/TestPrompts.cpp
    src/TestResources.cpp
    src/TestSupport.cpp
    src/TestTools.cpp
    src/main.cpp
)

target_link_libraries(mcp_test_server PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# fixture still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(mcp_test_server)
endif()

# Unlike the examples, the fixtures add libCppMcp's root to the include path so
# tests may reach private/** headers to exercise internals directly.
target_include_directories(mcp_test_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
)

install(TARGETS mcp_test_server DESTINATION bin)
