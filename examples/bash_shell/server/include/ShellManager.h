// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace McpShellServerExample {

class BashShell;

/**
 * @brief Thread-safe manager for bash shell instances.
 *
 * Handles the creation, retrieval, listing, and destruction of multiple
 * bash shell processes. Ensures that shell IDs are isolated per authenticated
 * principal/request owner.
 *
 * Thread-safety:
 * - Methods are synchronized internally.
 * - Commands on one `BashShell` are serialized by the shell; commands on
 * different shells may run concurrently.
 */
class ShellManager {
 public:
  ShellManager();
  ~ShellManager();

  /**
   * @brief Creates a new bash shell instance for a specific owner/principal.
   * @param owner_key Owner/principal key used to scope shell ids.
   * @return The generated unique internal shell ID, or an empty string on
   * failure.
   */
  std::string createShell(const std::string &owner_key);

  /**
   * @brief Executes a command in the specified bash shell.
   * @param shell_id The internal ID of the shell to target.
   * @param command The bash command string to execute.
   * @param error Output parameter used for reporting lookup/dispatch failures
   * (e.g. shell not found). Command/runtime errors are currently returned in
   * the output string produced by the shell.
   * @param onOutput An optional callback for streaming command output
   * incrementally.
   * @return The final complete output of the command execution.
   */
  std::string executeCommand(
      const std::string &shell_id, const std::string &command,
      std::string &error,
      const std::function<void(const std::string &)> &onOutput = nullptr);

  /**
   * @brief Closes and terminates a specific bash shell.
   * @param shell_id The internal ID of the shell to close.
   * @return True if the shell was found and closed, false otherwise.
   */
  bool closeShell(const std::string &shell_id);

  /**
   * @brief Retrieves a list of all currently tracked shells and their statuses.
   * @param ids Output vector to be populated with shell IDs.
   * @param active_status Output vector to be populated with boolean activity
   * statuses corresponding to the IDs.
   */
  void listShells(std::vector<std::string> &ids,
                  std::vector<bool> &active_status);

  /**
   * @brief Retrieves a shared pointer to a specific shell.
   * @param shell_id The internal ID of the shell.
   * @return The bash shell instance, or nullptr if not found.
   */
  std::shared_ptr<BashShell> getShell(const std::string &shell_id);

 private:
  std::unordered_map<std::string, std::shared_ptr<BashShell>> shells_;
  int next_shell_id_;
  std::mutex mutex_;
};

}  // namespace McpShellServerExample
