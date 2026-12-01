// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

namespace CppMcpServer {

/**
 * @brief Origin-header validation policy for the Streamable HTTP transport.
 *
 * Streamable HTTP servers MUST validate the `Origin` header and reject invalid
 * origins (HTTP 403) to defend against DNS-rebinding. This policy parses the
 * origin strictly as `scheme://host[:port]` (no path/query/fragment),
 * normalizes default ports, and only accepts loopback hosts whose effective
 * port matches the server's listen port.
 */
class OriginPolicy {
 public:
  /**
   * @brief Returns true if `origin` is allowed for a server listening on
   * `server_port`.
   *
   * An empty Origin is allowed (non-browser client). `null` is rejected.
   */
  static bool isAllowed(const std::string &origin, int server_port);
};

}  // namespace CppMcpServer
