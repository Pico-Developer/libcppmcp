// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/RequestMetadata.h"

#include "common/MCPDefines.h"

#include <utility>

namespace CppMcpClient {

RequestMetadata::RequestMetadata(std::string protocol_version,
                                 jsoncons::json client_info,
                                 jsoncons::json client_capabilities)
    : protocol_version_(std::move(protocol_version)),
      client_info_(std::move(client_info)),
      client_capabilities_(client_capabilities.is_object()
                               ? std::move(client_capabilities)
                               : jsoncons::json::object()) {}

void RequestMetadata::inject(jsoncons::json &params) const {
  if (!params.is_object()) {
    params = jsoncons::json::object();
  }
  jsoncons::json &meta = params[CppMcp::kKeyMeta];
  if (!meta.is_object()) {
    meta = jsoncons::json::object();
  }
  meta[CppMcp::kMetaProtocolVersion] = protocol_version_;
  meta[CppMcp::kMetaClientInfo] = client_info_;
  meta[CppMcp::kMetaClientCapabilities] = client_capabilities_;
}

}  // namespace CppMcpClient
