// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/SecureRandom.h"

#include <algorithm>
#include <limits>
#include <windows.h>

#include <bcrypt.h>

namespace CppMcp {

bool fillSecureRandom(unsigned char *data, std::size_t size) {
  if (data == nullptr) {
    return size == 0;
  }
  std::size_t offset = 0;
  while (offset < size) {
    const ULONG chunk = static_cast<ULONG>(std::min<std::size_t>(
        size - offset,
        static_cast<std::size_t>(std::numeric_limits<ULONG>::max())));
    if (::BCryptGenRandom(nullptr, data + offset, chunk,
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
      return false;
    }
    offset += chunk;
  }
  return true;
}

}  // namespace CppMcp
