// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/NotificationsHandler.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "server/MCPServer.h"

namespace CppMcpServer {

// NotificationsHandler: Lifecycle
// ============================================================================

NotificationsHandler::NotificationsHandler()
    : WireMethodHandler(
          {CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled)}) {}

NotificationsHandler::~NotificationsHandler() = default;

bool NotificationsHandler::handle(const WireRequestContext &ctx,
                                  const jsoncons::json &request,
                                  jsoncons::json &response,
                                  jsoncons::json &result) {
  (void)ctx;
  (void)result;

  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled)) ||
      !params.contains("requestId") ||
      !CppMcp::isJsonRpcId(params["requestId"])) {
    // notifications/cancelled is fire-and-forget; malformed cancellations are
    // ignored without a JSON-RPC response -- basic/utilities/cancellation.md
    // (notifications carry no reply).
    response = nullptr;
    return true;
  }

  const std::optional<CppMcp::RequestId> request_id =
      CppMcp::requestIdFromJson(params["requestId"]);
  if (request_id.has_value()) {
    getServer().onNotificationCancelCall(*request_id);
  }
  response = nullptr;
  return true;
}

}  // namespace CppMcpServer
