# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(console_client)

# Console client example. Notably it links ONLY CppMcp (no jsoncons): it uses
# the typed event helpers and needs no application JSON library. This is the
# minimal-dependency reference for client apps.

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

add_executable(console_client
    src/main.cpp
)

target_link_libraries(console_client PRIVATE CppMcp)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(console_client)
endif()

install(TARGETS console_client DESTINATION bin)
