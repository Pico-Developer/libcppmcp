// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Transport/MCPOAuth.h"

#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief A resolved signing key usable for JWT signature verification.
 */
struct ResolvedKey {
  /**
   * PEM-encoded public key (RSA/EC) or raw HMAC secret.
   */
  std::string key;
  /**
   * JOSE algorithm, e.g. `RS256`, `ES256`, `HS256`. May be empty when the key
   * source did not specify one (the token header `alg` is then used).
   */
  std::string algorithm;
  /**
   * True when `key` is a raw symmetric secret (HMAC), false for PEM public
   * keys.
   */
  bool is_symmetric = false;
};

/**
 * @brief Thread-safe resolver mapping a JWT `kid` to a verification key.
 *
 * Consults statically configured keys first, then a JWKS document fetched over
 * HTTPS (cached with a TTL and refreshed on an unknown `kid`). Tests can rely
 * solely on static keys to avoid network access.
 */
class JwksCache {
 public:
  explicit JwksCache(CppMcpServer::OAuth::OAuthConfig config);
  ~JwksCache();

  /**
   * @brief Resolves the verification key for a token `kid`.
   * @param kid Key id from the JWT header (may be empty).
   * @param out Receives the resolved key on success.
   * @return True if a key was found.
   */
  bool resolve(const std::string &kid, ResolvedKey &out);

 private:
  bool staticLookup(const std::string &kid, ResolvedKey &out) const;
  bool cacheLookupLocked(const std::string &kid, ResolvedKey &out) const;
  bool cacheFresh() const;
  bool fetchAndParse(std::map<std::string, ResolvedKey> &out) const;
  static bool fetchJwks(const std::string &uri, std::string &body);

  CppMcpServer::OAuth::OAuthConfig config_;
  mutable std::mutex mutex_;
  std::map<std::string, ResolvedKey> jwks_keys_;
  std::chrono::steady_clock::time_point fetched_at_{};
  bool have_fetched_ = false;
};

}  // namespace CppMcpServer
