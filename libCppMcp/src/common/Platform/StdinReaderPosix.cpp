// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/StdinReader.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <poll.h>
#include <unistd.h>

namespace CppMcp {

namespace {

class PosixStdinReader final : public StdinReader {
 public:
  StdinReadStatus read(std::string &output,
                       std::chrono::milliseconds timeout) override {
    output.clear();

    struct pollfd descriptor;
    descriptor.fd = STDIN_FILENO;
    descriptor.events = POLLIN;
    descriptor.revents = 0;

    const auto timeout_count = timeout.count();
    const int timeout_ms =
        timeout_count < 0
            ? -1
            : static_cast<int>(std::min<std::int64_t>(timeout_count, INT_MAX));
    const int result = ::poll(&descriptor, 1, timeout_ms);
    if (result < 0) {
      return errno == EINTR ? StdinReadStatus::Timeout : StdinReadStatus::Error;
    }
    if (result == 0) {
      return StdinReadStatus::Timeout;
    }
    if ((descriptor.revents & (POLLERR | POLLNVAL)) != 0) {
      return StdinReadStatus::Error;
    }
    if ((descriptor.revents & (POLLIN | POLLHUP)) == 0) {
      return StdinReadStatus::Timeout;
    }

    char buffer[4096];
    const ssize_t count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
    if (count < 0) {
      return errno == EINTR ? StdinReadStatus::Timeout : StdinReadStatus::Error;
    }
    if (count == 0) {
      return StdinReadStatus::EndOfFile;
    }
    output.assign(buffer, static_cast<std::size_t>(count));
    return StdinReadStatus::Data;
  }
};

}  // namespace

std::unique_ptr<StdinReader> createStdinReader() {
  return std::make_unique<PosixStdinReader>();
}

}  // namespace CppMcp
