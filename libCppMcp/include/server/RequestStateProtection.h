// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace CppMcpServer {

/**
 * @brief Context that limits where and how long protected MRTR state is valid.
 *
 * These fields prevent cross-version, cross-method, cross-principal, and
 * cross-request reuse and bound the replay window. They do not make a token
 * single-use; applications that require one-time consumption must track that
 * server-side.
 */
struct RequestStateBinding {
  /** MCP protocol version that issued the continuation state. */
  std::string protocol_version;
  /** Original MCP method, such as `tools/call`. */
  std::string method;
  /** Authenticated principal; empty only for anonymous calls. */
  std::string principal;
  /** Positive lifetime in seconds from protection time. */
  std::int64_t ttl_seconds = 0;
  /**
   * Stable digest of the original request fields that define the operation.
   *
   * Exclude retry-only fields such as `inputResponses` and `requestState`.
   */
  std::string request_digest;
};

/**
 * @brief Protects continuation state with HMAC-SHA256 and request binding.
 *
 * The state remains readable but is authenticated and bound to the supplied
 * protocol, method, principal, expiry, and request digest fields.
 * @param request_state Opaque application continuation state.
 * @param secret Secret with at least 32 bytes of high-entropy key material.
 * @param binding Complete replay-limiting context binding.
 * @return Protected token, or an empty string when validation/crypto fails.
 */
std::string protectRequestStateHmacSha256(const std::string &request_state,
                                          const std::string &secret,
                                          const RequestStateBinding &binding);

/**
 * @brief Verifies the bound HMAC form.
 *
 * @param protected_request_state Token returned by the protection helper.
 * @param secret Same 32-byte-or-longer secret used to protect it.
 * @param expected_binding Binding required for this retry request.
 * @return Original state, or nullopt on any format, integrity, expiry, or
 * binding failure.
 */
std::optional<std::string> verifyProtectedRequestStateHmacSha256(
    const std::string &protected_request_state, const std::string &secret,
    const RequestStateBinding &expected_binding);

/**
 * @brief Encrypts and authenticates continuation state with AES-256-GCM.
 *
 * @param request_state Opaque application continuation state.
 * @param secret Secret with at least 32 bytes of high-entropy key material.
 * @param binding Complete replay-limiting context binding.
 * @return Protected token, or an empty string when validation/crypto fails.
 */
std::string protectRequestStateAes256Gcm(const std::string &request_state,
                                         const std::string &secret,
                                         const RequestStateBinding &binding);

/**
 * @brief Verifies and decrypts AES-256-GCM continuation state.
 *
 * @param protected_request_state Token returned by the protection helper.
 * @param secret Same 32-byte-or-longer secret used to protect it.
 * @param expected_binding Binding required for this retry request.
 * @return Original state, or nullopt on any format, authentication, expiry, or
 * binding failure.
 */
std::optional<std::string> verifyProtectedRequestStateAes256Gcm(
    const std::string &protected_request_state, const std::string &secret,
    const RequestStateBinding &expected_binding);

}  // namespace CppMcpServer
