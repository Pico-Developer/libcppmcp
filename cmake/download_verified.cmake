# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
# =============================================================================
# Hash-verified downloader, run in CMake script mode (cmake -P).
#
# Required -D arguments: URL, OUTPUT (destination path), SHA256 (expected hash).
# Behavior: reuse OUTPUT if its hash already matches; otherwise download to a
# .part temp, verify the hash, and atomically rename into place. Any failure
# (bad args, hash mismatch, network error) aborts with FATAL_ERROR so callers
# never proceed with an unverified or partial artifact. TLS verification is on.
# =============================================================================
if(NOT DEFINED URL OR URL STREQUAL "")
    message(FATAL_ERROR "URL is required")
endif()
if(NOT DEFINED OUTPUT OR OUTPUT STREQUAL "")
    message(FATAL_ERROR "OUTPUT is required")
endif()
if(NOT DEFINED SHA256 OR SHA256 STREQUAL "")
    message(FATAL_ERROR "SHA256 is required")
endif()

if(EXISTS "${OUTPUT}")
    file(SHA256 "${OUTPUT}" EXISTING_SHA256)
    if(EXISTING_SHA256 STREQUAL SHA256)
        message(STATUS "Using cached ${OUTPUT}")
        return()
    endif()
    file(REMOVE "${OUTPUT}")
endif()

get_filename_component(OUTPUT_DIRECTORY "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${OUTPUT_DIRECTORY}")
set(TEMPORARY_OUTPUT "${OUTPUT}.part")
file(REMOVE "${TEMPORARY_OUTPUT}")

message(STATUS "Downloading ${URL}")
file(
    DOWNLOAD "${URL}" "${TEMPORARY_OUTPUT}"
    EXPECTED_HASH "SHA256=${SHA256}"
    STATUS DOWNLOAD_STATUS
    TLS_VERIFY ON
    SHOW_PROGRESS
)
list(GET DOWNLOAD_STATUS 0 STATUS_CODE)
list(GET DOWNLOAD_STATUS 1 STATUS_MESSAGE)
if(NOT STATUS_CODE EQUAL 0)
    file(REMOVE "${TEMPORARY_OUTPUT}")
    message(FATAL_ERROR "Download failed: ${STATUS_MESSAGE}")
endif()
file(RENAME "${TEMPORARY_OUTPUT}" "${OUTPUT}")
