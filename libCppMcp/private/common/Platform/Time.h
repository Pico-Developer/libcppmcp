// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <ctime>

namespace CppMcp {

/**
 * @brief Converts a timestamp to broken-down local time.
 * @param timestamp Source timestamp.
 * @param output Receives the converted local time.
 * @return True when the platform conversion succeeded.
 */
bool toLocalTime(std::time_t timestamp, std::tm &output);

/**
 * @brief Converts a timestamp to broken-down UTC.
 * @param timestamp Source timestamp.
 * @param output Receives the converted UTC time.
 * @return True when the platform conversion succeeded.
 */
bool toUtcTime(std::time_t timestamp, std::tm &output);

}  // namespace CppMcp
