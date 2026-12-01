// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <cstdint>
#include <optional>
#include <string>

namespace CppMcpServer {

/**
 * @brief Convenience builders for common typed Resource results.
 */
namespace ResourceHelper {
/**
 * @brief Builds a Resource result containing one text content item.
 * @param uri Resource URI.
 * @param text UTF-8 Resource text.
 * @param mime_type Optional MIME type.
 * @param cache_scope Cache visibility.
 * @param ttl_ms Cache lifetime hint in milliseconds; zero means immediately
 * stale.
 * @return Completed typed Resource result.
 * @throws std::invalid_argument when `uri` is invalid.
 */
CppMcp::ReadResourceResult textResult(
    std::string uri, std::string text,
    std::optional<std::string> mime_type = std::nullopt,
    CppMcp::CacheScope cache_scope = CppMcp::CacheScope::Private,
    std::uint64_t ttl_ms = 0);

/**
 * @brief Builds a Resource result containing one base64 blob content item.
 * @param uri Resource URI.
 * @param blob Standard-base64 encoded Resource bytes.
 * @param mime_type Optional MIME type.
 * @param cache_scope Cache visibility.
 * @param ttl_ms Cache lifetime hint in milliseconds; zero means immediately
 * stale.
 * @return Completed typed Resource result.
 * @throws std::invalid_argument when `uri` or `blob` is invalid.
 */
CppMcp::ReadResourceResult blobResult(
    std::string uri, std::string blob,
    std::optional<std::string> mime_type = std::nullopt,
    CppMcp::CacheScope cache_scope = CppMcp::CacheScope::Private,
    std::uint64_t ttl_ms = 0);
}  // namespace ResourceHelper

}  // namespace CppMcpServer
