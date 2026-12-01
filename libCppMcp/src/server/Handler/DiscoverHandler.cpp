// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/DiscoverHandler.h"

#include "private/common/MCPJson.h"
#include "private/server/Handler/WireRequestContext.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"

namespace CppMcpServer {

DiscoverHandler::DiscoverHandler(CapabilitiesCallback capabilities_callback)
    : WireMethodHandler(
          {CppMcp::toString(CppMcp::MethodNames::ServerDiscover)}),
      capabilities_callback_(std::move(capabilities_callback)) {}

DiscoverHandler::~DiscoverHandler() = default;

bool DiscoverHandler::handle(const WireRequestContext &ctx,
                             const jsoncons::json &request,
                             jsoncons::json &response, jsoncons::json &result) {
  (void)ctx;
  (void)request;
  (void)response;
  const MCPServer &server = getServer();
  result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  result["ttlMs"] = 0;
  result["cacheScope"] = "public";
  jsoncons::json versions(jsoncons::json_array_arg);
  for (const char *v : CppMcp::kSupportedMcpProtocolVersions) {
    versions.push_back(std::string(v));
  }
  result["supportedVersions"] = std::move(versions);
  result["capabilities"] = capabilities_callback_();
  const std::string instructions = server.getServerInstructions();
  if (!instructions.empty()) {
    result["instructions"] = instructions;
  }
  return true;
}

}  // namespace CppMcpServer
