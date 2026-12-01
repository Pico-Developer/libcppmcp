// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace CppMcp {

/**
 * @brief Result of one interruptible standard-input read.
 */
enum class StdinReadStatus : std::uint8_t {
  /** One or more bytes were appended to the output string. */
  Data,
  /** No bytes became available before the timeout. */
  Timeout,
  /** Standard input reached end-of-file. */
  EndOfFile,
  /** The read failed and the loop should terminate. */
  Error,
};

/**
 * @brief Platform abstraction for timeout-bounded reads from standard input.
 */
class StdinReader {
 public:
  virtual ~StdinReader();

  /**
   * @brief Waits for and reads the next input chunk.
   * @param output Receives bytes read during this call.
   * @param timeout Maximum wait duration.
   * @return Read outcome.
   */
  virtual StdinReadStatus read(std::string &output,
                               std::chrono::milliseconds timeout) = 0;
};

/**
 * @brief Creates the native standard-input strategy for the target platform.
 */
std::unique_ptr<StdinReader> createStdinReader();

}  // namespace CppMcp
