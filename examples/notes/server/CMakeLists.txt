# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(notes_server)

# Notes server example — the capstone the server tutorial builds toward.
# Buildable two ways: from the repo root (preferred) or standalone from this
# directory. To add a source file, append it to the add_executable list below.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# When built standalone (not from the repo root), pull in libCppMcp so the
# `CppMcp` target exists. When built from the root CMakeLists it is already
# added, so guard against a duplicate target.
if(NOT TARGET CppMcp)
    add_subdirectory(
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../libCppMcp
        ${CMAKE_CURRENT_BINARY_DIR}/libCppMcp
    )
endif()

add_executable(notes_server
    src/main.cpp
    src/NoteStore.cpp
    src/NoteTools.cpp
    src/NoteResources.cpp
    src/NotePrompts.cpp
    src/NoteAdvancedTools.cpp
)

target_include_directories(notes_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# This example serializes its own structured content with jsoncons (an
# application choice). The library API itself never requires it — see the
# console client, which links only CppMcp.
target_link_libraries(notes_server PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(notes_server)
endif()

install(TARGETS notes_server DESTINATION bin)
