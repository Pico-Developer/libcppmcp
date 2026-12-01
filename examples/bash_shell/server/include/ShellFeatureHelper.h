// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

namespace McpShellServerExample {

/**
 * @brief Helper utility to manage owner/principal prefixes for shell isolation.
 */
struct ShellFeatureHelper {
  /**
   * @brief Removes the internal owner prefix from a shell ID.
   * @param shell_id Internal shell id (potentially prefixed with `<owner>_`).
   * @param owner_key Owner/principal key used to scope shell ids.
   * @return The public shell id without the owner prefix.
   */
  static std::string stripClientPrefix(const std::string &shell_id,
                                       const std::string &owner_key);

  /**
   * @brief Prepends the owner key to a requested shell ID to form the internal
   * ID.
   * @param shell_id Public shell id (e.g. `shell_1`).
   * @param owner_key Owner/principal key used to scope shell ids.
   * @return Internal shell id scoped to the owner.
   */
  static std::string addClientPrefix(const std::string &shell_id,
                                     const std::string &owner_key);
};

}  // namespace McpShellServerExample
