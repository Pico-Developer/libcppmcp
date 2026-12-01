// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/Time.h"

namespace CppMcp {

bool toLocalTime(std::time_t timestamp, std::tm &output) {
  return ::localtime_s(&output, &timestamp) == 0;
}

bool toUtcTime(std::time_t timestamp, std::tm &output) {
  return ::gmtime_s(&output, &timestamp) == 0;
}

}  // namespace CppMcp
