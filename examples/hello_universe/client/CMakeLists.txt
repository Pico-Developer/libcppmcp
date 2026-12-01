# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(hello_universe_client)

# "Hello Universe" client over Streamable HTTP. Connects to an already-running
# server and uses the typed event helpers. Links only CppMcp.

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

add_executable(hello_universe_client src/main.cpp)

target_link_libraries(hello_universe_client PRIVATE CppMcp)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(hello_universe_client)
endif()

install(TARGETS hello_universe_client DESTINATION bin)
