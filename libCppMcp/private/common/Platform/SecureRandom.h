// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>

namespace CppMcp {

/**
 * @brief Fills a buffer from the target operating system's secure RNG.
 * @param data Destination buffer.
 * @param size Number of random bytes requested.
 * @return True when every byte was generated.
 */
bool fillSecureRandom(unsigned char *data, std::size_t size);

}  // namespace CppMcp
