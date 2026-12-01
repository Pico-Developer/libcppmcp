# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.15)

# =============================================================================
# The installable CppMcp static library (client + server + shared code).
#
# Common contributor edits:
#   * Add a new .cpp   -> add it to the add_library(CppMcp ...) source list.
#   * Add a public API header (include/**)      -> nothing to do here; the
#     install(DIRECTORY include/ ...) rule ships every *.h automatically.
#   * Add a private impl header (private/**)    -> also automatic; private
#     headers are on the include path but never installed.
#   * Bump a pinned dependency version/hash     -> edit cmake/CppMcpDependencies.cmake.
# =============================================================================
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppMcpVersion.cmake")
project(CppMcp VERSION ${CPPMCP_VERSION} LANGUAGES CXX)
# Pinned dependency versions + checksums (jsoncons, POCO, OpenSSL, toolchains).
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppMcpDependencies.cmake")
# First-party warning policy. Included here as well as at the workspace root so
# the library still gets warnings when configured as a standalone project.
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppMcpWarnings.cmake")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# Platform-specific process, RNG, stdin, and clock backends. Exactly one
# implementation of each is compiled per target OS; the shared *.cpp files hold
# the portable parts.
set(CPPMCP_PLATFORM_SOURCES
    src/common/Platform/ChildProcess.cpp
    src/common/Platform/StdinReader.cpp
)
if(WIN32)
    list(APPEND CPPMCP_PLATFORM_SOURCES
        src/common/Platform/ChildProcessWindows.cpp
        src/common/Platform/SecureRandomWindows.cpp
        src/common/Platform/StdinReaderWindows.cpp
        src/common/Platform/TimeWindows.cpp
    )
elseif(ANDROID)
    list(APPEND CPPMCP_PLATFORM_SOURCES
        src/common/Platform/ChildProcessAndroid.cpp
        src/common/Platform/SecureRandomPosix.cpp
        src/common/Platform/StdinReaderPosix.cpp
        src/common/Platform/TimePosix.cpp
    )
else()
    list(APPEND CPPMCP_PLATFORM_SOURCES
        src/common/Platform/ChildProcessPosix.cpp
        src/common/Platform/SecureRandomPosix.cpp
        src/common/Platform/StdinReaderPosix.cpp
        src/common/Platform/TimePosix.cpp
    )
endif()

# All library sources compiled into the single CppMcp archive. The list is
# grouped common -> client -> server; add new files under the matching group.
add_library(CppMcp STATIC
    ${CPPMCP_PLATFORM_SOURCES}

    src/common/MCPDefines.cpp
    src/common/MCPHttpHeaders.cpp
    src/common/MCPJson.cpp
    src/common/MCPTransportDefines.cpp
    src/common/MCPTypes.cpp
    src/common/MCPClientTypesJson.cpp
    src/common/MRTRTypesJson.cpp
    src/common/MCPTypesJson.cpp
    src/common/ThreadPool.cpp
    src/common/helper/JsonHelper.cpp

    src/client/MCPClient.cpp
    src/client/RequestMetadata.cpp
    src/client/RequestTracker.cpp
    src/client/helper/EventExtraction.cpp
    src/client/helper/ClientEventHelper.cpp
    src/client/helper/DiscoveryEventHelper.cpp
    src/client/helper/ToolsEventHelper.cpp
    src/client/helper/ResourcesEventHelper.cpp
    src/client/helper/PromptsEventHelper.cpp
    src/client/helper/CompletionEventHelper.cpp
    src/client/helper/NotificationEventHelper.cpp
    src/client/helper/InputRequestEventHelper.cpp
    src/client/helper/TasksEventHelper.cpp
    src/client/Transport/Transport.cpp
    src/client/Transport/StdioClientTransport.cpp
    src/client/Transport/PocoClientTransport.cpp

    src/server/RateLimiter.cpp
    src/server/ProgressRegistry.cpp
    src/server/ServerRuntime.cpp
    src/server/helper/CompletionHelper.cpp
    src/server/helper/InputContextHelper.cpp
    src/server/helper/PromptHelper.cpp
    src/server/helper/ResourceHelper.cpp
    src/server/helper/ToolHelper.cpp
    src/server/Handler/TaskManager.cpp
    src/server/Handler/MethodHandler.cpp
    src/server/Handler/WireMethodHandler.cpp
    src/server/Handler/WireRequestContext.cpp
    src/server/Handler/Registry.cpp
    src/server/Handler/RequestContext.cpp
    src/server/Rpc/RpcBase.cpp
    src/server/Rpc/Tool.cpp
    src/server/Rpc/Resource.cpp
    src/server/Rpc/ResourceTemplate.cpp
    src/server/Rpc/Prompt.cpp
    src/server/Rpc/CompletionProvider.cpp
    src/server/Rpc/ResourceProvider.cpp
    src/server/Rpc/MCPJsonValidation.cpp
    src/server/Rpc/JsonSchemaValidator.cpp
    src/server/Rpc/ToolSchema.cpp
    src/server/Transport/McpWireProtocol.cpp
    src/server/Transport/McpWireContent.cpp
    src/server/Transport/McpWireRequest.cpp
    src/server/Transport/ProtocolVersionPolicy.cpp
    src/server/Transport/SseStreamManager.cpp
    src/server/MCPServer.cpp
    src/server/Transport/MCPOAuth.cpp
    src/server/Handler/DiscoverHandler.cpp
    src/server/Handler/NotificationsHandler.cpp
    src/server/Handler/ToolsHandler.cpp
    src/server/Handler/ToolsTaskHandler.cpp
    src/server/Handler/ToolsRegistry.cpp
    src/server/Handler/ResourcesHandler.cpp
    src/server/Handler/PromptsHandler.cpp
    src/server/Handler/SubscriptionsHandler.cpp
    src/server/Handler/CompletionHandler.cpp
    src/server/Logger.cpp
    src/server/Transport/Transport.cpp
    src/server/Transport/StdioTransport.cpp
    src/server/Transport/OriginPolicy.cpp
    src/server/Transport/PocoTransport.cpp
    src/server/RequestStateProtection.cpp
    src/server/Transport/AuthHelper.cpp
    src/server/Transport/JwtValidator.cpp
    src/server/Transport/JwksCache.cpp
)

set_target_properties(CppMcp PROPERTIES OUTPUT_NAME CppMcp)
# First-party compiler warnings (PRIVATE; never inherited by consumers).
cppmcp_apply_warnings(CppMcp)
# PIC lets downstream consumers link this static archive into their own shared
# libraries without relink errors.
set_target_properties(CppMcp PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    VERSION ${PROJECT_VERSION}
)
# Namespaced alias so in-tree consumers can link CppMcp::CppMcp, matching the
# name exported to installed-package consumers.
add_library(CppMcp::CppMcp ALIAS CppMcp)

# Internal JSON parsing and JSON Schema 2020-12 validation use a pinned
# jsoncons release (Boost Software License, header-only). It is a build-only
# implementation dependency and is NOT part of the installed CppMcp API, so it
# never appears in the exported package. If a parent project already provides a
# jsoncons target we reuse it; otherwise we fetch the pinned, checksum-verified
# tarball.
if(NOT TARGET jsoncons AND NOT TARGET jsoncons::jsoncons)
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_GetProperties(jsoncons)
    if(NOT jsoncons_POPULATED)
        FetchContent_Populate(
            jsoncons
            URL "${CPPMCP_JSONCONS_URL}"
            URL_HASH "SHA256=${CPPMCP_JSONCONS_SHA256}"
        )
    endif()
    add_library(CppMcpJsoncons INTERFACE)
    target_include_directories(CppMcpJsoncons SYSTEM INTERFACE
        "${jsoncons_SOURCE_DIR}/include"
    )
    add_library(jsoncons::jsoncons ALIAS CppMcpJsoncons)
endif()
# Normalize a bare `jsoncons` target (some providers omit the namespace alias)
# to the jsoncons::jsoncons name the rest of this file uses.
if(TARGET jsoncons AND NOT TARGET jsoncons::jsoncons)
    add_library(jsoncons::jsoncons ALIAS jsoncons)
endif()

# OpenSSL: prefer an explicitly provided config package (cross builds set
# OpenSSL_DIR to a pinned build); fall back to the system module otherwise.
if(DEFINED OpenSSL_DIR AND
   EXISTS "${OpenSSL_DIR}/OpenSSLConfig.cmake")
    find_package(OpenSSL 3 CONFIG REQUIRED)
else()
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
endif()
# POCO provides the HTTP/SSE transport and networking primitives.
find_package(Poco REQUIRED COMPONENTS Net NetSSL Crypto Foundation)

target_compile_features(CppMcp PUBLIC cxx_std_17)

# Public include root: only headers under include/ are part of the API. The
# BUILD_INTERFACE path is used in-tree; INSTALL_INTERFACE is used by consumers
# of the installed package.
target_include_directories(CppMcp PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/CppMcp>
)

# Private include root: makes private/** headers reachable as
# "private/..." during the build. Not exposed to consumers.
target_include_directories(CppMcp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
# jsoncons headers are SYSTEM+PRIVATE: implementation-only, and SYSTEM keeps
# third-party warnings out of our build.
target_include_directories(CppMcp SYSTEM PRIVATE
    $<TARGET_PROPERTY:jsoncons::jsoncons,INTERFACE_INCLUDE_DIRECTORIES>
)

# POCO/OpenSSL are PUBLIC because the public headers do not expose them but the
# static archive's symbols require them at link time for every consumer.
target_link_libraries(CppMcp PUBLIC
    Poco::Net
    Poco::NetSSL
    Poco::Crypto
    Poco::Foundation
    OpenSSL::Crypto
)
# Windows-only: bcrypt backs the secure-random source; the defines keep
# <windows.h> from clobbering std::min/max and trim its surface area.
if(WIN32)
    target_link_libraries(CppMcp PRIVATE bcrypt)
    target_compile_definitions(CppMcp PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# The Android child-process backend is never compiled into the library on a
# POSIX host, so clang-tidy would never see it. This excluded-from-build object
# library exists only to give the style gate a compile target for that source.
set(CPPMCP_TIDY_COVERAGE_SOURCES)
if(UNIX AND NOT ANDROID)
    list(APPEND CPPMCP_TIDY_COVERAGE_SOURCES
        src/common/Platform/ChildProcessAndroid.cpp
    )
endif()
if(CPPMCP_TIDY_COVERAGE_SOURCES)
    add_library(CppMcpTidyCoverage OBJECT EXCLUDE_FROM_ALL
        ${CPPMCP_TIDY_COVERAGE_SOURCES}
    )
    target_compile_features(CppMcpTidyCoverage PRIVATE cxx_std_17)
    target_include_directories(CppMcpTidyCoverage PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_include_directories(CppMcpTidyCoverage SYSTEM PRIVATE
        $<TARGET_PROPERTY:jsoncons::jsoncons,INTERFACE_INCLUDE_DIRECTORIES>
    )
endif()

# -----------------------------------------------------------------------------
# Install + package export.
#
# Together these rules make `find_package(CppMcp CONFIG)` work for downstream
# projects: they install the archive, every public header, the generated
# package config/version files, and the license/attribution files. jsoncons is
# deliberately absent — consumers never see it.
# -----------------------------------------------------------------------------

# Where the generated CMake package files (CppMcpConfig*.cmake) are installed.
set(CPPMCP_CMAKE_INSTALL_DIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/CppMcp"
    CACHE STRING "Install path for CppMcp CMake package files"
)

# Expand cmake/CppMcpConfig.cmake.in into the package config a consumer loads.
configure_package_config_file(
    cmake/CppMcpConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/CppMcpConfig.cmake"
    INSTALL_DESTINATION "${CPPMCP_CMAKE_INSTALL_DIR}"
)

# SameMajorVersion: consumers requesting 1.x accept any 1.y package.
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/CppMcpConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)

# Install the archive and record it in the exported target set.
install(
    TARGETS CppMcp
    EXPORT CppMcpTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/CppMcp"
)

# Ship the entire public header tree. A new header under include/ is packaged
# automatically — no edit needed here.
install(
    DIRECTORY include/
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/CppMcp"
    FILES_MATCHING
    PATTERN "*.h"
    PATTERN "*.hpp"
)

# License + attribution files required for redistribution.
install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/CppMcp"
)

# Apache 2.0 requires the NOTICE attribution text to travel with redistributions.
install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../NOTICE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/CppMcp"
)

install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../CONTRIBUTOR"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/CppMcp"
)

install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../THIRD_PARTY_NOTICES.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/CppMcp"
)

# jsoncons is compiled in (not shipped as an API), so its license must still
# travel with the binary.
install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/jsoncons/LICENSE"
    DESTINATION
        "${CMAKE_INSTALL_DATADIR}/licenses/CppMcp/third_party/jsoncons"
)

install(
    EXPORT CppMcpTargets
    FILE CppMcpTargets.cmake
    NAMESPACE CppMcp::
    DESTINATION "${CPPMCP_CMAKE_INSTALL_DIR}"
)

install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/CppMcpConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/CppMcpConfigVersion.cmake"
    DESTINATION "${CPPMCP_CMAKE_INSTALL_DIR}"
)
