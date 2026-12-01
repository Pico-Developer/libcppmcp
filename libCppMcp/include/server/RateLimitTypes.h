// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace CppMcpServer {

/**
 * @brief Selects which identity dimension owns token-bucket state.
 *
 * The selected scope is combined with the JSON-RPC method and, when present,
 * an object key such as a Tool name or Resource URI. The stateless protocol
 * has no sessions, so buckets are owned by the server process.
 */
enum class RateLimitScope : std::uint8_t {
  /** One bucket per authenticated principal, falling back to anonymous. */
  Principal,
  /** One bucket per JSON-RPC method name. */
  Method,
  /** One shared bucket for all requests handled by the server process. */
  Global,
};

/**
 * @brief Token-bucket rule for one rate-limited operation.
 *
 * `capacity` is the maximum number of immediately available tokens.
 * `refill_per_second` controls how quickly tokens are restored; zero creates a
 * fixed one-shot budget. Disabled and zero-capacity rules allow by default.
 */
struct RateLimitRule {
  /** Whether this rule participates in admission. */
  bool enabled = false;
  /** Maximum token count for each resolved bucket. */
  std::size_t capacity = 0;
  /** Tokens restored per second; zero creates a fixed budget. */
  double refill_per_second = 0.0;
  /** Human-readable denial message. */
  std::string message = "Rate limit exceeded";
};

/**
 * @brief Server rate-limit policy resolved before request dispatch.
 *
 * Rule precedence is object rule, method rule, then the default rule.
 * Cancellation notifications bypass admission so overloaded servers can still
 * stop work.
 */
struct RateLimitConfig {
  /** Master switch for this policy snapshot. */
  bool enabled = false;
  /** Identity dimension used to resolve bucket keys. */
  RateLimitScope scope = RateLimitScope::Principal;
  /** Fallback rule when no method/object rule matches. */
  RateLimitRule default_rule;
  /** Method-name-specific rules. */
  std::map<std::string, RateLimitRule> method_rules;
  /** Object-specific rules grouped by method and object key. */
  std::map<std::string, std::map<std::string, RateLimitRule>> object_rules;
};

/**
 * @brief Normalized request metadata used for rate-limit admission checks.
 */
struct RateLimitRequest {
  /** Transport tag such as `http` or `stdio`. */
  std::string transport;
  /** Authenticated principal, or empty for anonymous traffic. */
  std::string principal;
  /** JSON-RPC method. */
  std::string method;
  /** Optional Tool name, Resource URI, Prompt name, Task id, or ref key. */
  std::string extra_key;
  /** Whether this item has no JSON-RPC response id. */
  bool is_notification = false;
};

/**
 * @brief Result of a rate-limit admission check.
 */
struct RateLimitDecision {
  /** Whether the request consumed a token and may proceed. */
  bool allowed = true;
  /** Suggested delay before retrying a denied request. */
  std::uint64_t retry_after_ms = 0;
  /** Human-readable admission result. */
  std::string message;
};

}  // namespace CppMcpServer
