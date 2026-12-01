# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)

# =============================================================================
# Workspace build entry point.
#
# This top-level file wires together the library, its examples, and its test
# fixtures. Most contributors only edit this file to add a new example or test
# subdirectory (see the profile blocks near the bottom). To add or remove
# library source files, edit libCppMcp/CMakeLists.txt instead.
#
# Build with:  cmake -S . -B build/<name> [-DCPPMCP_BUILD_PROFILE=all|library|examples]
# =============================================================================

# Keep source and build trees separate so generated files never pollute the
# checkout. `build.sh` always configures into build/targets/<platform>.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "In-source builds are not supported. Configure with "
        "`cmake -S . -B build/<name>`.")
endif()

# The single source of truth for the project version lives in one small module
# so the library, package config, and Doxygen all read the same value.
include(cmake/CppMcpVersion.cmake)
project(CppMcpWorkspace VERSION ${CPPMCP_VERSION} LANGUAGES CXX)

# C++17, no compiler extensions, applied to every target in the workspace.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Emit compile_commands.json so clang-tidy / editors can find include paths.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# First-party warning policy (cppmcp_apply_warnings). Included at the workspace
# level so the library, examples, and test fixtures can all opt their own
# targets in. Consumers of the installed package are never affected.
include(cmake/CppMcpWarnings.cmake)

# CPPMCP_BUILD_PROFILE selects how much of the workspace to configure:
#   all       - library + test fixtures + examples (default; used by CI)
#   library   - just the installable CppMcp library
#   examples  - library + runnable examples, but no test fixtures
# Narrowing the profile speeds up focused builds (e.g. docs or a single sample).
set(CPPMCP_BUILD_PROFILE "all" CACHE STRING
    "Build profile: all, library, or examples")
set_property(CACHE CPPMCP_BUILD_PROFILE PROPERTY STRINGS all library examples)

if(NOT CPPMCP_BUILD_PROFILE MATCHES "^(all|library|examples)$")
    message(FATAL_ERROR
        "CPPMCP_BUILD_PROFILE must be all, library, or examples")
endif()

# The library itself is always configured — every profile needs the CppMcp
# target to link against.
add_subdirectory(libCppMcp)

# Translate the profile string into two booleans the blocks below switch on.
set(CPPMCP_BUILD_FIXTURES OFF)
set(CPPMCP_BUILD_EXAMPLE_TARGETS OFF)
if(CPPMCP_BUILD_PROFILE STREQUAL "all")
    set(CPPMCP_BUILD_FIXTURES ON)
    set(CPPMCP_BUILD_EXAMPLE_TARGETS ON)
elseif(CPPMCP_BUILD_PROFILE STREQUAL "examples")
    set(CPPMCP_BUILD_EXAMPLE_TARGETS ON)
endif()

# The bash-shell reference server drives real child processes and POSIX pipes,
# so it is only built on non-Android UNIX hosts.
if(CPPMCP_BUILD_EXAMPLE_TARGETS AND UNIX AND NOT ANDROID)
    add_subdirectory(examples/bash_shell/server bash_shell)
endif()

# Test fixtures and CTest registrations. Add a new C++ fixture executable by
# creating tests/cpp/<name>/CMakeLists.txt and adding an add_subdirectory()
# line here, then register it with add_test() so `ctest` picks it up.
if(CPPMCP_BUILD_FIXTURES)
    include(CTest)
    add_subdirectory(tests/cpp/server_fixture testMcpServer)
    add_subdirectory(tests/cpp/client_fixture testMcpClient)
    add_subdirectory(tests/cpp/schema_validator testSchemaValidator)

    add_test(
        NAME cppmcp_server_selftest
        COMMAND mcp_test_server --selftest
    )
    add_test(
        NAME cppmcp_client_selftest
        COMMAND mcp_test_client --selftest
    )
    # The stdio integration test launches the server fixture as a child
    # process, which is meaningless when cross-compiling for another host.
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(
            NAME cppmcp_stdio_integration
            COMMAND mcp_test_client
                --stdio
                --server-bin $<TARGET_FILE:mcp_test_server>
                --suite testMcpServer
        )
    endif()
endif()

# Runnable examples. Each example project lives under examples/<project>/ with a
# server/ and/or client/ subdirectory. To add one, create its CMakeLists.txt and
# add an add_subdirectory(<path> <binary-dir-name>) line here.
if(CPPMCP_BUILD_EXAMPLE_TARGETS)
    add_subdirectory(examples/hello/server server_hello)
    add_subdirectory(examples/hello/client client_hello)
    add_subdirectory(examples/hello_universe/server server_hello_universe)
    add_subdirectory(examples/hello_universe/client client_hello_universe)
    add_subdirectory(examples/notes/server server_notes)
    add_subdirectory(examples/console/client client_console)
    add_subdirectory(examples/math3d/server server_math3d)
    add_subdirectory(examples/math3d/client client_math3d)
endif()
