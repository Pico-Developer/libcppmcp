# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)
project(CppMcpPackageConsumer LANGUAGES CXX)

# Downstream-consumer smoke test. Unlike every other CMakeLists here, this one
# does NOT add libCppMcp as a subdirectory: it links the INSTALLED package via
# find_package(CppMcp CONFIG). build.sh configures it against a fresh install
# prefix to prove the exported package (headers, config, deps) is self-contained
# and, critically, does not leak the private jsoncons dependency.
if(NOT TARGET CppMcp::CppMcp)
  find_package(CppMcp 1.0 CONFIG REQUIRED)
endif()

add_executable(cppmcp_package_consumer main.cpp)
target_link_libraries(cppmcp_package_consumer PRIVATE CppMcp::CppMcp)
