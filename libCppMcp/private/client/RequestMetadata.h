// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include <mutex>
#include <string>

namespace CppMcpClient {

/**
 * @brief Immutable client identity injected into every request `_meta`.
 */
class RequestMetadata {
 public:
  RequestMetadata(std::string protocol_version, jsoncons::json client_info,
                  jsoncons::json client_capabilities);

  void inject(jsoncons::json &params) const;

 private:
  std::string protocol_version_;
  jsoncons::json client_info_;
  jsoncons::json client_capabilities_;
};

}  // namespace CppMcpClient
