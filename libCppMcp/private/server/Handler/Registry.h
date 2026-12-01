// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/RpcBase.h"

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace CppMcpServer {

class WireMethodHandler;

/**
 * @brief Thread-safe registry of RpcBase-derived objects shared by the MCP
 * surface handlers (Tools, Prompts, Resources, Completion).
 *
 * Centralizes the register / unregister-by-key / unregister-by-instance /
 * snapshot / empty boilerplate that every handler otherwise repeats, including
 * the mutex discipline and the `bindServer` lifecycle (bound on add, unbound
 * on remove). Surface-specific side effects (rate-limit rule install/remove and
 * `list_changed` broadcasts) stay in the handler: registration and removal
 * return the affected object so the caller can act after the mutation.
 *
 * @tparam T RpcBase-derived registered type (Tool, Prompt, ...).
 */
template <typename T>
class Registry {
 public:
  /**
   * @param owner WireMethodHandler used to build each object's runtime
   * services.
   */
  explicit Registry(WireMethodHandler *owner);
  ~Registry();

  /**
   * @brief Adds `obj` only if no existing item satisfies `conflict` (evaluated
   * under the registry lock, so the check + insert are atomic).
   *
   * Used where a key must be unique across the registry (e.g. tool names). The
   * conflict test is run against each already-registered item.
   * @return The stored object on success, or null when `obj` was null or a
   * conflicting item already exists (in which case `obj` is left unbound).
   */
  std::shared_ptr<T> addIfAbsent(
      std::shared_ptr<T> object,
      const std::function<bool(const T &)> &conflict);

  /**
   * @brief Removes the given instance (unbinding it).
   * @return The removed object, or null when it was not registered.
   */
  std::shared_ptr<T> removeByInstance(const std::shared_ptr<T> &instance);

  /** @brief Returns a snapshot copy for lock-free iteration. */
  std::vector<std::shared_ptr<T>> snapshot() const;

  /**
   * @brief Returns the first registered object satisfying `predicate`
   * (evaluated under the registry lock), or null when none matches.
   *
   * Centralizes the "find the target object by key" scan that surface handlers
   * would otherwise repeat.
   */
  std::shared_ptr<T> findIf(
      const std::function<bool(const T &)> &predicate) const;

  /**
   * @brief Removes and unbinds the first item matching `predicate`.
   *
   * Used where the removal key differs from the stored object (e.g. Tools
   * remove by wrapped Tool identity, not by the stored ToolDefinition).
   * @return The removed object, or null when none matched.
   */
  std::shared_ptr<T> removeIf(
      const std::function<bool(const std::shared_ptr<T> &)> &predicate);

  /** @brief Reports whether any object is registered. */
  bool empty() const;

 private:
  WireMethodHandler *owner_ = nullptr;
  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<T>> items_;
};

}  // namespace CppMcpServer
