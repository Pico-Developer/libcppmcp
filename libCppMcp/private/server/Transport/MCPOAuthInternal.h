// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Transport/MCPOAuth.h"

#include <map>
#include <string>
#include <vector>

namespace CppMcpServer {
namespace OAuth {

/** @brief RFC 9728 well-known path for protected resource metadata. */
extern const char *const kProtectedResourcePath;

std::string toLowerAscii(std::string value);
bool startsWithCaseInsensitive(const std::string &value,
                               const std::string &prefix);
std::string trimAscii(const std::string &value);

std::string headerValueCaseInsensitive(
    const std::map<std::string, std::string> &headers, const std::string &name);

std::string bearerTokenFromHeaders(
    const std::map<std::string, std::string> &headers);

std::string joinUrlPath(const std::string &base, const std::string &path);
std::string metadataUrlForResource(const std::string &resource);

std::vector<std::string> uniqueScopes(const std::vector<std::string> &scopes);
std::vector<std::string> scopesFromClaims(const jsoncons::json &claims);
bool hasAllScopes(const std::vector<std::string> &granted,
                  const std::vector<std::string> &required);
jsoncons::json scopesToJsonArray(const std::vector<std::string> &scopes);

bool matchConfiguredValue(const std::string &actual,
                          const std::string &configured,
                          bool prefix_match = false);
std::string stringAtDottedPath(const jsoncons::json &root, std::string path);
std::string stringParamFromPayload(const jsoncons::json &payload,
                                   const std::string &name);
std::vector<std::string> requiredScopesForJsonRpc(
    const OAuthConfig &config, const std::string &json_rpc_method,
    const jsoncons::json &payload);

jsoncons::json buildProtectedResourceMetadata(const OAuthConfig &config);

std::string buildChallenge(const std::string &resource_metadata_url,
                           const std::string &error,
                           const std::vector<std::string> &scopes,
                           const std::string &error_description);

}  // namespace OAuth
}  // namespace CppMcpServer
