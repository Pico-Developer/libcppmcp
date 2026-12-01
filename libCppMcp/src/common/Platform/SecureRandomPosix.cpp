// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/SecureRandom.h"

#include <cerrno>
#include <cstddef>

#if defined(__APPLE__)
#include <cstdlib>
#else
#include <fcntl.h>
#if !defined(__ANDROID__)
#include <sys/random.h>
#endif
#include <unistd.h>
#endif

namespace CppMcp {

bool fillSecureRandom(unsigned char *data, std::size_t size) {
  if (data == nullptr) {
    return size == 0;
  }
#if defined(__APPLE__)
  arc4random_buf(data, size);
  return true;
#else
  std::size_t offset = 0;
#if !defined(__ANDROID__)
  while (offset < size) {
    const ssize_t count = ::getrandom(data + offset, size - offset, 0);
    if (count > 0) {
      offset += static_cast<std::size_t>(count);
      continue;
    }
    if (count < 0 && errno == EINTR) {
      continue;
    }
    break;
  }
  if (offset == size) {
    return true;
  }
#endif

  int descriptor = ::open("/dev/urandom", O_RDONLY);
  if (descriptor < 0) {
    return false;
  }
  while (offset < size) {
    const ssize_t count = ::read(descriptor, data + offset, size - offset);
    if (count > 0) {
      offset += static_cast<std::size_t>(count);
      continue;
    }
    if (count < 0 && errno == EINTR) {
      continue;
    }
    break;
  }
  ::close(descriptor);
  return offset == size;
#endif
}

}  // namespace CppMcp
