# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(math3d_server)

# Math3D server example: one Tool per source file, plus a binary (JPEG)
# Resource. Demonstrates Tasks and blob resources. Add a new Tool by creating
# its .cpp and appending it to the add_executable list below.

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

add_executable(math3d_server
    src/main.cpp
    src/Math3D.cpp
    src/AddNumbersTool.cpp
    src/MultiplyNumbersTool.cpp
    src/MultiplyMatrices4x4Tool.cpp
    src/TransformVectorTool.cpp
    src/MultiplyLargeMatricesTool.cpp
    src/PortraitResource.cpp
)

target_include_directories(math3d_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(math3d_server PRIVATE CppMcp jsoncons::jsoncons)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(math3d_server)
endif()

# The server serves a bundled JPEG as a Resource, so copy the asset next to the
# binary after each build. This lets the example run straight from the build
# tree (mcpfolder/ is resolved relative to the executable).
add_custom_command(
    TARGET math3d_server
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            $<TARGET_FILE_DIR:math3d_server>/mcpfolder
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/mcpfolder/praveen.jpeg
            $<TARGET_FILE_DIR:math3d_server>/mcpfolder/praveen.jpeg
)

install(TARGETS math3d_server DESTINATION bin)
# The installed binary resolves the asset the same relative way, so ship it too.
install(
    FILES mcpfolder/praveen.jpeg
    DESTINATION bin/mcpfolder
)
