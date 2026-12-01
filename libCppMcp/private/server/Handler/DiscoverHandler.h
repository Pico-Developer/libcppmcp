// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Handler/WireMethodHandler.h"

#include <functional>
namespace CppMcpServer {

/**
 * @brief Internal handler for MCP server discovery.
 *
 * Implements `server/discover`, returning supported protocol versions, server
 * information, advertised capabilities, optional instructions, and experimental
 * capabilities. Discovery has no embedder-facing registration API, so this
 * handler remains private to the server implementation.
 */
class DiscoverHandler final : public WireMethodHandler {
 public:
  using CapabilitiesCallback = std::function<jsoncons::json()>;

  /** @brief Creates the `server/discover` handler. */
  explicit DiscoverHandler(CapabilitiesCallback capabilities_callback);

  /** @brief Releases discovery handler state. */
  ~DiscoverHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

 private:
  CapabilitiesCallback capabilities_callback_;
};

}  // namespace CppMcpServer
