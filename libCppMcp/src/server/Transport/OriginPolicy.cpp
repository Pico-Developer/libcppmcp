// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/OriginPolicy.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>

namespace CppMcpServer {

bool OriginPolicy::isAllowed(const std::string &origin, int server_port) {
  // Origin validation defends against DNS-rebinding (basic/transports.md,
  // Security Warning): only same-origin loopback callers on the server's own
  // port are accepted. An absent Origin is a non-browser client (allowed); the
  // opaque "null" origin is rejected.
  if (origin.empty()) {
    return true;
  }
  if (origin == "null") {
    return false;
  }

  const std::string http = "http://";
  const std::string https = "https://";

  size_t off = std::string::npos;
  int default_port = 0;
  if (origin.rfind(http, 0) == 0) {
    off = http.size();
    default_port = 80;
  } else if (origin.rfind(https, 0) == 0) {
    off = https.size();
    default_port = 443;
  }
  if (off == std::string::npos) {
    return false;
  }

  std::string hostport = origin.substr(off);
  // A valid Origin is scheme://host[:port] with no path, query, or fragment.
  if (hostport.find('/') != std::string::npos) {
    return false;
  }
  if (hostport.find('?') != std::string::npos) {
    return false;
  }
  if (hostport.find('#') != std::string::npos) {
    return false;
  }

  std::string host;
  std::string port_str;
  if (!hostport.empty() && hostport.front() == '[') {
    const size_t rb = hostport.find(']');
    if (rb == std::string::npos) {
      return false;
    }
    host = hostport.substr(0, rb + 1);
    if (rb + 1 < hostport.size()) {
      if (hostport[rb + 1] != ':') {
        return false;
      }
      port_str = hostport.substr(rb + 2);
    }
  } else {
    const size_t colon = hostport.find(':');
    if (colon == std::string::npos) {
      host = hostport;
    } else {
      host = hostport.substr(0, colon);
      port_str = hostport.substr(colon + 1);
    }
  }

  // Host comparison is case-insensitive (RFC 3986/9110); normalize to lower
  // ASCII before matching loopback literals.
  for (char &c : host) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }

  const bool is_loopback_host =
      (host == "127.0.0.1" || host == "localhost" || host == "[::1]" ||
       host == "[0:0:0:0:0:0:0:1]");
  if (!is_loopback_host) {
    return false;
  }

  std::int64_t effective_port = default_port;
  if (!port_str.empty()) {
    char *endp = nullptr;
    const std::int64_t p = std::strtol(port_str.c_str(), &endp, 10);
    if (endp == port_str.c_str() || *endp != '\0' || p < 0 || p > 65535) {
      return false;
    }
    effective_port = p;
  }
  return effective_port == server_port;
}

}  // namespace CppMcpServer
