// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Handler/WireMethodHandler.h"

namespace CppMcpServer {

/**
 * @brief Internal handler for MCP client notifications.
 *
 * Implements:
 * - `notifications/cancelled` (no response; routes cancellation via MCPServer)
 */
class NotificationsHandler final : public WireMethodHandler {
 public:
  /** @brief Creates the handler for `notifications/cancelled`. */
  NotificationsHandler();

  /**
   * @brief Releases notification handler state.
   */
  ~NotificationsHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;
};

}  // namespace CppMcpServer
