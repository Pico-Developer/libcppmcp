// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/helper/ResourceHelper.h"

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <stdexcept>
#include <utility>

namespace CppMcpServer {
namespace {

void validateResourceUri(const std::string &uri) {
  if (!CppMcp::isValidUri(uri)) {
    throw std::invalid_argument("Resource URI must be a valid URI");
  }
}

void validateResourceBlob(const std::string &blob) {
  std::string decoded;
  if (!CppMcp::base64Decode(blob, decoded)) {
    throw std::invalid_argument(
        "Resource blob must be canonical standard Base64");
  }
}

}  // namespace

CppMcp::ReadResourceResult ResourceHelper::textResult(
    std::string uri, std::string text, std::optional<std::string> mime_type,
    CppMcp::CacheScope cache_scope, std::uint64_t ttl_ms) {
  validateResourceUri(uri);
  CppMcp::ReadResourceResult result;
  result.contents.push_back(CppMcp::ResourceContents::makeText(
      std::move(uri), std::move(text), std::move(mime_type)));
  result.cacheScope = cache_scope;
  result.ttlMs = ttl_ms;
  return result;
}

CppMcp::ReadResourceResult ResourceHelper::blobResult(
    std::string uri, std::string blob, std::optional<std::string> mime_type,
    CppMcp::CacheScope cache_scope, std::uint64_t ttl_ms) {
  validateResourceUri(uri);
  validateResourceBlob(blob);
  CppMcp::ReadResourceResult result;
  result.contents.push_back(CppMcp::ResourceContents::makeBlob(
      std::move(uri), std::move(blob), std::move(mime_type)));
  result.cacheScope = cache_scope;
  result.ttlMs = ttl_ms;
  return result;
}

}  // namespace CppMcpServer
