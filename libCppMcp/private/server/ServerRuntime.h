// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPHttpHeaders.h"

#include "server/RateLimiter.h"

#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Internal services needed by server transports.
 */
class ServerRuntime {
 public:
  virtual ~ServerRuntime();

  virtual std::vector<CppMcp::McpHeaderParamSpec> toolHeaderSpecs(
      const std::string &tool_name) const = 0;
  virtual RateLimiter &rateLimiter() = 0;
  virtual void onStreamClosed(const std::string &stream_key) = 0;
};

}  // namespace CppMcpServer
