// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>

namespace McpShellServerExample {

/**
 * @brief Represents a single persistent, interactive bash process.
 *
 * Manages the piping of stdin/stdout to allow executing sequential commands
 * while maintaining environment state (e.g., directory changes, variables).
 */
class BashShell {
 public:
  /**
   * @brief Constructs a BashShell instance.
   * @param id The unique identifier for this shell session.
   */
  explicit BashShell(const std::string &id);
  ~BashShell();

  /**
   * @brief Forks and launches the bash process, establishing I/O pipes.
   * @return True if the bash shell started successfully, false otherwise.
   */
  bool start();

  /**
   * @brief Executes a specific bash command string and reads the output.
   * @param command The raw command string to run.
   * @param onOutput Optional callback for streaming chunked stdout/stderr
   * incrementally.
   * @return The full consolidated output of the command execution.
   */
  std::string executeCommand(
      const std::string &command,
      const std::function<void(const std::string &)> &onOutput = nullptr);

  /**
   * @brief Closes pipes and cleanly terminates the child bash process.
   */
  void closeShell();

  /**
   * @brief Gets the unique identifier for this shell.
   * @return A constant reference to the shell ID string.
   */
  const std::string &getId() const;

  /**
   * @brief Indicates whether this instance still has an associated child PID.
   * @return True if a PID is recorded (i.e., the shell has not been closed),
   * false otherwise.
   *
   * Note: this is not a definitive liveness check; the PID can be present even
   * if the child has already exited.
   */
  bool isActive() const;

  /**
   * @brief Gets the internal process ID (PID) of the shell.
   * @return The PID.
   */
  pid_t getPid() const;

 private:
  /**
   * @brief Reads a single chunk of output from the shell's stdout pipe.
   * @return The read string chunk (can be empty if no data is available).
   */
  std::string readOutput();

  std::string shell_id_;
  mutable std::mutex command_mutex_;
  pid_t pid_;
  int input_fd_;
  int output_fd_;
};

}  // namespace McpShellServerExample
