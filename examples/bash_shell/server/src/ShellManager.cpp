// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellManager.h"

#include "BashShell.h"

namespace McpShellServerExample {

// ShellManager
// ============================================================================

ShellManager::ShellManager() : next_shell_id_(1) {}

ShellManager::~ShellManager() = default;

// ShellManager::createShell
// ---------------------------------------------------------------------------

std::string ShellManager::createShell(const std::string &owner_key) {
  std::lock_guard<std::mutex> lock(mutex_);

  // Prefix generated shell ids with the owner/principal key so independently
  // authenticated callers cannot collide or access each other's shells.
  std::string shell_id =
      owner_key + "_shell_" + std::to_string(next_shell_id_++);
  auto shell = std::make_shared<BashShell>(shell_id);

  if (shell->start()) {
    shells_[shell_id] = shell;
    return shell_id;
  }

  return "";  // Empty string denotes failure
}

// ShellManager::executeCommand
// ---------------------------------------------------------------------------

std::string ShellManager::executeCommand(
    const std::string &shell_id, const std::string &command, std::string &error,
    const std::function<void(const std::string &)> &onOutput) {
  std::shared_ptr<BashShell> shell;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = shells_.find(shell_id);
    if (it == shells_.end()) {
      error = "Shell not found";
      return "";
    }
    shell = it->second;
  }

  // Execute command outside the lock to allow concurrent execution on different
  // shells
  return shell->executeCommand(command, onOutput);
}

// ShellManager::closeShell
// ---------------------------------------------------------------------------

bool ShellManager::closeShell(const std::string &shell_id) {
  std::shared_ptr<BashShell> shell;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = shells_.find(shell_id);
    if (it == shells_.end()) {
      return false;
    }
    shell = it->second;
    shells_.erase(it);
  }

  // Close shell outside the lock to prevent blocking other operations during
  // termination
  shell->closeShell();
  return true;
}

// ShellManager::listShells
// ---------------------------------------------------------------------------

void ShellManager::listShells(std::vector<std::string> &ids,
                              std::vector<bool> &active_status) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto &pair : shells_) {
    ids.push_back(pair.first);
    active_status.push_back(pair.second->isActive());
  }
}

// ShellManager::getShell
// ---------------------------------------------------------------------------

std::shared_ptr<BashShell> ShellManager::getShell(const std::string &shell_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = shells_.find(shell_id);
  if (it != shells_.end()) {
    return it->second;
  }
  return nullptr;
}

}  // namespace McpShellServerExample
