// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellFeatureHelper.h"

namespace McpShellServerExample {

std::string ShellFeatureHelper::stripClientPrefix(
    const std::string &shell_id, const std::string &owner_key) {
  const std::string prefix = owner_key + "_";
  if (shell_id.find(prefix) == 0) {
    return shell_id.substr(prefix.length());
  }
  return shell_id;
}

std::string ShellFeatureHelper::addClientPrefix(const std::string &shell_id,
                                                const std::string &owner_key) {
  return owner_key + "_" + shell_id;
}

}  // namespace McpShellServerExample
