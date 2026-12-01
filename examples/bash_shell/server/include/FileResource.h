// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Resource.h"

#include <string>

namespace McpShellServerExample {

/**
 * @brief A resource representing a file in a specific shell's directory.
 *
 * The resource URI is namespaced per shell so two shells with the same filename
 * do not collide.
 */
class FileResource : public CppMcpServer::Resource {
 public:
  /**
   * @brief Constructs a FileResource.
   * @param filepath The absolute path to the file.
   * @param shell_id The ID of the shell this resource belongs to.
   */
  explicit FileResource(const std::string &filepath,
                        const std::string &shell_id);

  /**
   * @brief Reads the file content from disk for MCP `resources/read`.
   * @param ctx Per-call execution context.
   * @return Text content as a string, binary content as `{ "blob": "<base64>"
   * }`, or an error string.
   * Filesystem failures are returned as text Resource contents.
   */
  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override;

 private:
  std::string filepath_;
  std::string shell_id_;
};

}  // namespace McpShellServerExample
