# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(mcp_bash_server)

# Reference server example: exposes interactive bash shells as Tools/Resources
# with auth. UNIX-only (uses real child processes + pipes), so the repo root
# only adds it on non-Android UNIX hosts.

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

add_executable(mcp_bash_server
    src/main.cpp
    src/BashShell.cpp
    src/ShellManager.cpp
    src/ShellCreateTool.cpp
    src/ShellExecuteTool.cpp
    src/ShellCloseTool.cpp
    src/ShellListTool.cpp
    src/ShellFeatureHelper.cpp
    src/AnalyzeOutputPrompt.cpp
    src/SystemInfoPrompt.cpp
    src/ShellUsageGuidePrompt.cpp
    src/ShellResourceProvider.cpp
    src/FileResource.cpp
    src/ShellResourceTemplate.cpp
)

target_include_directories(mcp_bash_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Link against the unified client/server MCP static library.
target_link_libraries(mcp_bash_server PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(mcp_bash_server)
endif()

install(TARGETS mcp_bash_server DESTINATION bin)
