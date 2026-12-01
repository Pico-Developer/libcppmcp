// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireMethodHandler.h"

#include <memory>
#include <string>
#include <vector>

namespace CppMcpServer {

class CompletionProvider;

/**
 * @brief Handler for the MCP `completion/complete` method.
 *
 * Implements:
 * - `completion/complete`
 *
 * Owns a standalone registry of `CompletionProvider` instances, mirroring how
 * `PromptsHandler` owns prompts. Completions have no `list_changed`
 * notification in the MCP spec, so registry mutation does not broadcast.
 *
 * This handler is private to the library, so its registry is stored directly.
 */
class CompletionHandler final : public WireMethodHandler {
 public:
  CompletionHandler();
  ~CompletionHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

  /**
   * @brief Register a completion provider keyed by its reference.
   */
  bool registerCompletionProvider(std::shared_ptr<CompletionProvider> provider);
  /**
   * @brief Unregister a specific provider instance.
   */
  bool unregisterCompletionProvider(
      const std::shared_ptr<CompletionProvider> &provider);
  /**
   * @brief Return a copy of the current provider registry for lock-free
   * iteration.
   */
  std::vector<std::shared_ptr<CompletionProvider>> snapshotCompletionProviders()
      const;
  /**
   * @brief Whether any providers are registered (drives the `completions`
   * server capability).
   */
  bool hasCompletionProviders() const;

 private:
  bool handleComplete(const WireRequestContext &ctx,
                      const jsoncons::json &request, jsoncons::json &response,
                      jsoncons::json &result);
  bool onProviderRemoved(const std::shared_ptr<CompletionProvider> &removed);

  Registry<CompletionProvider> registry_;
};

}  // namespace CppMcpServer
