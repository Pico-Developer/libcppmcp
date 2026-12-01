// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/Time.h"

namespace CppMcp {

bool toLocalTime(std::time_t timestamp, std::tm &output) {
  return ::localtime_r(&timestamp, &output) != nullptr;
}

bool toUtcTime(std::time_t timestamp, std::tm &output) {
  return ::gmtime_r(&timestamp, &output) != nullptr;
}

}  // namespace CppMcp
