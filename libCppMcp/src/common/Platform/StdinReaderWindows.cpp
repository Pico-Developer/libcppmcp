// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/StdinReader.h"

#include <algorithm>
#include <cstdint>
#include <thread>
#include <windows.h>

namespace CppMcp {

namespace {

class WindowsStdinReader final : public StdinReader {
 public:
  StdinReadStatus read(std::string &output,
                       std::chrono::milliseconds timeout) override {
    output.clear();
    HANDLE input = ::GetStdHandle(STD_INPUT_HANDLE);
    if (input == nullptr || input == INVALID_HANDLE_VALUE) {
      return StdinReadStatus::Error;
    }

    if (::GetFileType(input) == FILE_TYPE_PIPE) {
      const bool infinite = timeout.count() < 0;
      const auto deadline = infinite
                                ? std::chrono::steady_clock::time_point::max()
                                : std::chrono::steady_clock::now() + timeout;
      for (;;) {
        DWORD available = 0;
        if (::PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) ==
            FALSE) {
          const DWORD error = ::GetLastError();
          return error == ERROR_BROKEN_PIPE ? StdinReadStatus::EndOfFile
                                            : StdinReadStatus::Error;
        }
        if (available > 0) {
          break;
        }
        if (!infinite && std::chrono::steady_clock::now() >= deadline) {
          return StdinReadStatus::Timeout;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
    } else {
      const auto timeout_count = timeout.count();
      const DWORD timeout_ms =
          timeout_count < 0
              ? INFINITE
              : static_cast<DWORD>(std::min<std::int64_t>(
                    timeout_count, static_cast<std::int64_t>(MAXDWORD - 1)));
      const DWORD wait_result = ::WaitForSingleObject(input, timeout_ms);
      if (wait_result == WAIT_TIMEOUT) {
        return StdinReadStatus::Timeout;
      }
      if (wait_result != WAIT_OBJECT_0) {
        return StdinReadStatus::Error;
      }
    }

    char buffer[4096];
    DWORD read_count = 0;
    if (::ReadFile(input, buffer, sizeof(buffer), &read_count, nullptr) ==
        FALSE) {
      const DWORD error = ::GetLastError();
      return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF
                 ? StdinReadStatus::EndOfFile
                 : StdinReadStatus::Error;
    }
    if (read_count == 0) {
      return StdinReadStatus::EndOfFile;
    }
    output.assign(buffer, static_cast<std::size_t>(read_count));
    return StdinReadStatus::Data;
  }
};

}  // namespace

std::unique_ptr<StdinReader> createStdinReader() {
  return std::make_unique<WindowsStdinReader>();
}

}  // namespace CppMcp
