// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace CppMcp {

/**
 * @brief Platform abstraction for a child process connected through pipes.
 *
 * The client stdio transport owns one instance per run. `stop()` closes child
 * stdin, terminates a child that does not exit promptly, and causes blocked
 * stdout/stderr reads to finish.
 */
class ChildProcess {
 public:
  virtual ~ChildProcess();

  /**
   * @brief Launches the executable and arguments in `command`.
   * @param command Executable followed by arguments.
   * @return True when the child and all three pipes were created.
   */
  virtual bool start(const std::vector<std::string> &command) = 0;

  /**
   * @brief Writes bytes to the child's standard input.
   * @param data Bytes to write.
   * @param size Number of bytes.
   * @return True when every byte was written.
   */
  virtual bool writeStdin(const char *data, std::size_t size) = 0;

  /**
   * @brief Reads bytes from the child's standard output.
   * @param data Destination buffer.
   * @param capacity Destination capacity.
   * @return Positive byte count, zero for EOF, or -1 for an error.
   */
  virtual std::ptrdiff_t readStdout(char *data, std::size_t capacity) = 0;

  /**
   * @brief Reads bytes from the child's standard error.
   * @param data Destination buffer.
   * @param capacity Destination capacity.
   * @return Positive byte count, zero for EOF, or -1 for an error.
   */
  virtual std::ptrdiff_t readStderr(char *data, std::size_t capacity) = 0;

  /**
   * @brief Stops and reaps the child process.
   *
   * Idempotent. Existing read calls finish after the child closes its inherited
   * output handles.
   */
  virtual void stop() = 0;
};

/** @brief Creates the native child-process strategy for the target platform. */
std::unique_ptr<ChildProcess> createChildProcess();

}  // namespace CppMcp
