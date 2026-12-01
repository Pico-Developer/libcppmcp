// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireMethodHandler.h"

#include <memory>
#include <string>
#include <vector>

namespace CppMcpServer {

class Prompt;

/**
 * @brief Handler for MCP prompt methods.
 *
 * Implements:
 * - `prompts/list`
 * - `prompts/get`
 *
 * This class is private to the library, so its registry is stored directly.
 */
class PromptsHandler final : public WireMethodHandler {
 public:
  PromptsHandler();
  ~PromptsHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

  /**
   * @brief Register a prompt and broadcast
   * `notifications/prompts/list_changed`.
   */
  bool registerPrompt(std::shared_ptr<Prompt> prompt);
  /**
   * @brief Unregister a specific prompt instance; broadcasts list_changed if
   * removed.
   */
  bool unregisterPrompt(const std::shared_ptr<Prompt> &prompt);
  /**
   * @brief Return a copy of the current prompt registry for lock-free
   * iteration.
   */
  std::vector<std::shared_ptr<Prompt>> snapshotPrompts() const;
  /**
   * @brief Whether any prompts are registered (drives the `prompts` server
   * capability).
   */
  bool hasPrompts() const;

 private:
  bool handlePromptsList(const WireRequestContext &ctx,
                         const jsoncons::json &request,
                         jsoncons::json &response, jsoncons::json &result);
  bool handlePromptsGet(const WireRequestContext &ctx,
                        const jsoncons::json &request, jsoncons::json &response,
                        jsoncons::json &result);
  bool onPromptRemoved(const std::shared_ptr<Prompt> &removed);
  void broadcastListChanged();

  Registry<Prompt> registry_;
};

}  // namespace CppMcpServer
