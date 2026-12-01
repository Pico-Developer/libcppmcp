// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/RateLimitTypes.h"

#include <memory>
#include <string>

namespace CppMcpServer {

/**
 * @brief Server-owned rate limiter for JSON-RPC method and object admission.
 *
 * Configure through `MCPServer::rateLimiter()`. The limiter owns its
 * token-bucket state directly (the stateless protocol has no per-session
 * store). Public state is hidden behind a PIMPL to keep ABI/layout independent
 * of internals.
 */
class RateLimiter {
 public:
  /** @brief Constructs a limiter with an empty (disabled) policy. */
  RateLimiter();
  /**
   * @brief Constructs a limiter with an initial policy.
   * @param config Initial policy snapshot.
   */
  explicit RateLimiter(RateLimitConfig config);
  /** @brief Releases policy and token-bucket state. */
  ~RateLimiter();

  /** @brief Moves policy and bucket state from another limiter. */
  RateLimiter(RateLimiter &&) noexcept;
  /**
   * @brief Replaces this limiter by moving another limiter's state.
   * @param other Limiter whose state is transferred.
   * @return This limiter.
   */
  RateLimiter &operator=(RateLimiter &&other) noexcept;

  /**
   * @brief Replaces the complete policy snapshot.
   * @param config New policy snapshot.
   */
  void setConfig(RateLimitConfig config);
  /**
   * @brief Returns a copy of the current policy snapshot.
   * @return Current policy.
   */
  RateLimitConfig config() const;
  /**
   * @brief Enables or disables the current policy without replacing it.
   * @param enabled New master-switch value.
   */
  void setEnabled(bool enabled);
  /**
   * @brief Reports whether the current policy is enabled.
   * @return Current master-switch value.
   */
  bool enabled() const;
  /**
   * @brief Adds/replaces a method-specific rule without replacing the policy.
   * @param method JSON-RPC method name.
   * @param rule Rule to store.
   */
  void setMethodRule(std::string method, RateLimitRule rule);
  /**
   * @brief Removes a method-specific rule.
   * @param method JSON-RPC method name.
   * @return True when a rule existed.
   */
  bool removeMethodRule(const std::string &method);
  /**
   * @brief Adds/replaces an object-specific rule for `method` and object key.
   * @param method JSON-RPC method name.
   * @param extra_key Tool name, URI, Prompt name, Task id, or reference key.
   * @param rule Rule to store.
   */
  void setObjectRule(const std::string &method, const std::string &extra_key,
                     RateLimitRule rule);
  /**
   * @brief Removes an object-specific rule.
   * @param method JSON-RPC method name.
   * @param extra_key Object key.
   * @return True when a rule existed.
   */
  bool removeObjectRule(const std::string &method,
                        const std::string &extra_key);

  /**
   * @brief Checks request admission and consumes one token when admitted.
   * @param request Normalized request metadata.
   * @return Admission decision.
   */
  RateLimitDecision checkAndConsume(const RateLimitRequest &request) const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
