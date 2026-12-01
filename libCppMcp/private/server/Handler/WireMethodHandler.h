// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPDefines.h"

#include <memory>
#include <string>
#include <vector>

namespace CppMcpServer {

class MCPServer;
struct WireRequestContext;

/**
 * @brief Private parsed-JSON dispatch base for built-in MCP handlers.
 */
class WireMethodHandler {
 public:
  explicit WireMethodHandler(std::vector<std::string> method_names);
  virtual ~WireMethodHandler();

  const std::vector<std::string> &methodNames() const noexcept;

  virtual bool handle(const WireRequestContext &ctx,
                      const jsoncons::json &request, jsoncons::json &response,
                      jsoncons::json &result) = 0;
  virtual bool onNotificationCancelCall(const jsoncons::json &request_id);
  virtual void onStreamClosed(const std::string &stream_key);

  bool sendNotification(
      const std::string &stream_key, const std::string &method,
      const jsoncons::json &params = jsoncons::json::object()) const;
  bool sendProgressNotification(const std::string &stream_key,
                                const jsoncons::json &progress_token,
                                double progress, double total,
                                const std::string &message) const;
  bool notifyResourceUpdated(const std::string &uri) const;

  bool bindServer(MCPServer *server);
  MCPServer &server();
  const MCPServer &server() const;

 protected:
  MCPServer &getServer();
  const MCPServer &getServer() const;

  /**
   * @brief Broadcasts a `.../list_changed` notification to subscribers of the
   * given capability. Shared by the Tools/Prompts/Resources handlers, which
   * differ only in the capability key and notification method.
   */
  void broadcastListChanged(const std::string &capability_key,
                            CppMcp::MethodNames method);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
