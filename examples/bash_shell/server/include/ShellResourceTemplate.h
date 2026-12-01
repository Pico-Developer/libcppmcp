// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/ResourceTemplate.h"

namespace McpShellServerExample {

/**
 * @brief Resource template for file resources exposed by this server.
 *
 * This template expands into the same URI shape used by `FileResource`:
 * `shell://<shellId><absolute_path>`
 */
class ShellResourceTemplate final : public CppMcpServer::ResourceTemplate {
 public:
  /**
   * @brief Defines the URI template, name, and required `shellId`/`path`
   * arguments.
   */
  ShellResourceTemplate();
};

}  // namespace McpShellServerExample
