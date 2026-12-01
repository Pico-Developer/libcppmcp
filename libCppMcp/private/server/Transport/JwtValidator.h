// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"
#include "private/server/Transport/JwksCache.h"

#include "server/Transport/MCPOAuth.h"

#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Outcome of validating a bearer JWT against the configured policy.
 */
struct TokenValidationResult {
  /**
   * True when the token's signature and all required claims are valid.
   */
  bool ok = false;
  /**
   * Subject (`sub`) principal of the validated token.
   */
  std::string principal;
  /**
   * Granted scopes parsed from the `scope` (space-delimited) or `scp` (array)
   * claim.
   */
  std::vector<std::string> scopes;
  /**
   * Full decoded claim set (JWT payload) on success.
   */
  jsoncons::json claims = jsoncons::json::object();
  /**
   * Machine-readable failure reason (e.g. `invalid_token`,
   * `insufficient_scope`) when `ok` is false.
   */
  std::string error;
  /**
   * Human-readable failure description when `ok` is false.
   */
  std::string error_description;
};

/**
 * @brief Validates OAuth bearer JWTs (signature + `iss`/`aud`/`exp`/`nbf`).
 *
 * Signature verification uses the keys resolved by an internal JWKS cache
 * (static keys and/or a remote JWKS document). Audience binding (`aud` must
 * contain the configured resource) is enforced per RFC 8707.
 */
class JwtValidator {
 public:
  explicit JwtValidator(CppMcpServer::OAuth::OAuthConfig config);
  ~JwtValidator();

  /**
   * @brief Validates a compact-serialized JWT.
   * @param token The raw JWT string (`header.payload.signature`).
   * @return Validation result with principal/scopes/claims or an error.
   */
  TokenValidationResult validate(const std::string &token);

 private:
  bool issuerAllowed(const std::string &issuer) const;

  CppMcpServer::OAuth::OAuthConfig config_;
  JwksCache jwks_;
};

}  // namespace CppMcpServer
