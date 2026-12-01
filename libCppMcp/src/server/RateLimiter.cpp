// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/RateLimiter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <tuple>
#include <utility>

namespace CppMcpServer {

namespace {

struct BucketState {
  double tokens = 0.0;
  std::chrono::steady_clock::time_point last_refill{};
  // Rule shape captured on the last refill so the eviction sweep can tell,
  // without the originating rule, whether a bucket has fully refilled.
  double capacity = 0.0;
  double refill_per_second = 0.0;
};

// Once the live bucket count crosses the watermark, each consume sweeps out
// fully-refilled buckets (see pruneRefilledBucketsLocked). If the sweep cannot
// bring the map back under the hard cap -- only possible under a flood of
// distinct principals all actively in debt -- the whole map is cleared as a
// memory backstop, momentarily resetting every bucket to full.
constexpr std::size_t kBucketPruneWatermark = 4096;
constexpr std::size_t kBucketHardCap = 8192;

}  // namespace

class RateLimiter::Impl {
 public:
  Impl() = default;
  explicit Impl(RateLimitConfig cfg) : config_(std::move(cfg)) {}

  void setConfig(RateLimitConfig cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    config_ = std::move(cfg);
    buckets_.clear();
  }

  RateLimitConfig getConfig() const {
    std::lock_guard<std::mutex> lock(mu_);
    return config_;
  }

  void setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    if (config_.enabled != enabled) {
      buckets_.clear();
    }
    config_.enabled = enabled;
  }

  bool enabled() const {
    std::lock_guard<std::mutex> lock(mu_);
    return config_.enabled;
  }

  void setMethodRule(std::string method, RateLimitRule rule) {
    if (method.empty()) {
      return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    config_.method_rules[std::move(method)] = std::move(rule);
    buckets_.clear();
  }

  bool removeMethodRule(const std::string &method) {
    if (method.empty()) {
      return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    const bool removed = config_.method_rules.erase(method) > 0;
    if (removed) {
      buckets_.clear();
    }
    return removed;
  }

  void setObjectRule(const std::string &method, const std::string &extra_key,
                     RateLimitRule rule) {
    if (method.empty() || extra_key.empty()) {
      return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    config_.object_rules[method][extra_key] = std::move(rule);
    buckets_.clear();
  }

  bool removeObjectRule(const std::string &method,
                        const std::string &extra_key) {
    if (method.empty() || extra_key.empty()) {
      return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    auto method_it = config_.object_rules.find(method);
    if (method_it == config_.object_rules.end()) {
      return false;
    }
    const bool removed = method_it->second.erase(extra_key) > 0;
    if (method_it->second.empty()) {
      config_.object_rules.erase(method_it);
    }
    if (removed) {
      buckets_.clear();
    }
    return removed;
  }

  RateLimitDecision checkAndConsume(const RateLimitRequest &request) const {
    RateLimitConfig config_snapshot;
    {
      std::lock_guard<std::mutex> lock(mu_);
      config_snapshot = config_;
    }

    if (!config_snapshot.enabled) {
      return allowDecision();
    }
    const RateLimitRule rule = ruleForRequest(config_snapshot, request);
    return consume(request, rule, config_snapshot);
  }

  RateLimitDecision consume(const RateLimitRequest &request,
                            const RateLimitRule &rule,
                            const RateLimitConfig &cfg) const {
    if (!rule.enabled || rule.capacity == 0) {
      return allowDecision();
    }

    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mu_);
    // Bound the bucket map before inserting. In the stateless model the key can
    // include an attacker-influenced principal, so without this the map would
    // grow for the process lifetime (memory-exhaustion vector).
    if (buckets_.size() >= kBucketPruneWatermark) {
      pruneRefilledBucketsLocked(now);
      if (buckets_.size() >= kBucketHardCap) {
        buckets_.clear();
      }
    }
    const auto key = bucketKeyFor(cfg, request);
    BucketState &bucket = buckets_[key];

    if (bucket.last_refill == std::chrono::steady_clock::time_point{}) {
      bucket.tokens = static_cast<double>(rule.capacity);
      bucket.last_refill = now;
    } else if (rule.refill_per_second > 0.0) {
      const std::chrono::duration<double> elapsed = now - bucket.last_refill;
      bucket.tokens =
          std::min(static_cast<double>(rule.capacity),
                   bucket.tokens + elapsed.count() * rule.refill_per_second);
      bucket.last_refill = now;
    }
    bucket.capacity = static_cast<double>(rule.capacity);
    bucket.refill_per_second = rule.refill_per_second;

    if (bucket.tokens >= 1.0) {
      bucket.tokens -= 1.0;
      return allowDecision();
    }

    RateLimitDecision denied;
    denied.allowed = false;
    denied.message =
        rule.message.empty() ? "Rate limit exceeded" : rule.message;
    if (rule.refill_per_second > 0.0) {
      const double seconds = (1.0 - bucket.tokens) / rule.refill_per_second;
      denied.retry_after_ms = static_cast<std::uint64_t>(
          std::max(1.0, std::ceil(seconds * 1000.0)));
    } else {
      denied.retry_after_ms = 1000;
    }
    return denied;
  }

  static RateLimitDecision allowDecision() { return RateLimitDecision{}; }

  // Drops buckets that have refilled to full capacity. A full bucket is
  // behaviorally identical to a never-created one (fresh buckets start full),
  // so this frees memory for idle principals without changing any decision.
  // Caller must hold mu_. Const because buckets_ is mutable (the const
  // consume() path prunes before inserting).
  void pruneRefilledBucketsLocked(
      std::chrono::steady_clock::time_point now) const {
    for (auto it = buckets_.begin(); it != buckets_.end();) {
      const BucketState &bucket = it->second;
      double tokens = bucket.tokens;
      if (bucket.refill_per_second > 0.0 &&
          bucket.last_refill != std::chrono::steady_clock::time_point{}) {
        const std::chrono::duration<double> elapsed = now - bucket.last_refill;
        tokens = std::min(bucket.capacity,
                          tokens + elapsed.count() * bucket.refill_per_second);
      }
      if (tokens >= bucket.capacity) {
        it = buckets_.erase(it);
      } else {
        ++it;
      }
    }
  }

  static RateLimitRule ruleForRequest(const RateLimitConfig &cfg,
                                      const RateLimitRequest &request) {
    if (!request.extra_key.empty()) {
      const auto method_it = cfg.object_rules.find(request.method);
      if (method_it != cfg.object_rules.end()) {
        const auto object_it = method_it->second.find(request.extra_key);
        if (object_it != method_it->second.end()) {
          return object_it->second;
        }
      }
    }
    const auto it = cfg.method_rules.find(request.method);
    if (it != cfg.method_rules.end()) {
      return it->second;
    }
    return cfg.default_rule;
  }

  static std::tuple<RateLimitScope, std::string, std::string, std::string>
  bucketKeyFor(const RateLimitConfig &cfg, const RateLimitRequest &request) {
    std::string scope_key;
    switch (cfg.scope) {
      case RateLimitScope::Global:
        break;
      case RateLimitScope::Method:
        scope_key = request.method;
        break;
      case RateLimitScope::Principal:
      default:
        scope_key = request.principal;
        break;
    }
    return {cfg.scope, std::move(scope_key), request.method, request.extra_key};
  }

 private:
  mutable std::mutex mu_;
  RateLimitConfig config_;
  // Server-owned token buckets keyed by structured scope/method/object values.
  // There is no per-session store in the stateless model. The map is bounded by
  // pruneRefilledBucketsLocked (drops idle/full buckets past a watermark) with
  // a hard-cap clear as a backstop, so an attacker-influenced principal key
  // cannot grow it without bound. Mutable so the const consume() path can
  // refill.
  mutable std::map<
      std::tuple<RateLimitScope, std::string, std::string, std::string>,
      BucketState>
      buckets_;
};

RateLimiter::RateLimiter() : impl_(std::make_unique<Impl>()) {}

RateLimiter::RateLimiter(RateLimitConfig config)
    : impl_(std::make_unique<Impl>(std::move(config))) {}

RateLimiter::~RateLimiter() = default;

RateLimiter::RateLimiter(RateLimiter &&) noexcept = default;

RateLimiter &RateLimiter::operator=(RateLimiter &&) noexcept = default;

void RateLimiter::setConfig(RateLimitConfig config) {
  impl_->setConfig(std::move(config));
}

RateLimitConfig RateLimiter::config() const { return impl_->getConfig(); }

void RateLimiter::setEnabled(bool enabled) { impl_->setEnabled(enabled); }

bool RateLimiter::enabled() const { return impl_->enabled(); }

void RateLimiter::setMethodRule(std::string method, RateLimitRule rule) {
  impl_->setMethodRule(std::move(method), std::move(rule));
}

bool RateLimiter::removeMethodRule(const std::string &method) {
  return impl_->removeMethodRule(method);
}

void RateLimiter::setObjectRule(const std::string &method,
                                const std::string &extra_key,
                                RateLimitRule rule) {
  impl_->setObjectRule(method, extra_key, std::move(rule));
}

bool RateLimiter::removeObjectRule(const std::string &method,
                                   const std::string &extra_key) {
  return impl_->removeObjectRule(method, extra_key);
}

RateLimitDecision RateLimiter::checkAndConsume(
    const RateLimitRequest &request) const {
  return impl_->checkAndConsume(request);
}

}  // namespace CppMcpServer
