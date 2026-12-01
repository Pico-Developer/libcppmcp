# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(math3d_client)

# Math3D client example. It brings its OWN JSON library (POCO JSON) to build
# dynamic matrix payloads, demonstrating that an app can pick any JSON library
# without the CppMcp API forcing one on it.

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

add_executable(math3d_client
    src/main.cpp
)

# Poco::JSON is this example's application JSON library, unrelated to the
# library's private jsoncons dependency.
find_package(Poco REQUIRED COMPONENTS JSON)
target_link_libraries(math3d_client PRIVATE CppMcp Poco::JSON)

# First-party warnings when built from the workspace root (guarded so this
# example still configures standalone, where the policy module is absent).
if(COMMAND cppmcp_apply_warnings)
    cppmcp_apply_warnings(math3d_client)
endif()

install(TARGETS math3d_client DESTINATION bin)
