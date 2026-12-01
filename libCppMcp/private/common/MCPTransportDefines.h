// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"

#include <cstddef>
#include <cstdint>

namespace CppMcp {

// HTTP header names (Streamable HTTP transport, SEP-2243).
extern const char *const kHeaderMcpProtocolVersion;
extern const char *const kHeaderMcpMethod;
extern const char *const kHeaderMcpName;
extern const char *const kHeaderMcpParamPrefix;

// StdioTransport read timeout used to re-check shutdown state.
extern const int kStdioReadTimeoutMs;

// Client Streamable HTTP network-operation backstops.
extern const int kClientHttpConnectTimeoutSeconds;
extern const int kClientHttpSendTimeoutSeconds;
extern const int kClientHttpNotificationReceiveTimeoutSeconds;

// Streamable HTTP body/header size guards.
extern const size_t kStreamableHttpMaxHeaderBytes;
extern const size_t kMcpMaxMessageBytes;
extern const size_t kStreamableHttpMaxBodyBytes;

// MIME strings.
extern const char *const kMimeTextEventStream;
extern const char *const kMimeApplicationJson;
extern const char *const kMimeApplicationJsonUtf8;
extern const char *const kAcceptPostValue;

// HTTP header names.
extern const char *const kHeaderAccept;
extern const char *const kHeaderAcceptPost;
extern const char *const kHeaderOrigin;
extern const char *const kHeaderContentType;

// HTTP status codes used by Streamable HTTP transport.
enum class HttpStatus : std::uint16_t {
  Ok = 200,
  Accepted = 202,
  NoContent = 204,
  BadRequest = 400,
  Forbidden = 403,
  NotFound = 404,
  MethodNotAllowed = 405,
  PayloadTooLarge = 413,
  RequestHeaderFieldsTooLarge = 431,
  InternalServerError = 500,
  NotImplemented = 501,
  GatewayTimeout = 504,
};

int toInt(HttpStatus status);

// Internal _meta key used by transports to stamp authenticated principal into
// request dispatch. The transport always overwrites any client-supplied value,
// so it cannot be spoofed from the wire.
extern const char *const kMetaPrincipal;

// Internal _meta key used by transports to stamp the token's granted scopes
// (JSON array of strings) into request dispatch. Like the principal, it is
// server-set and overwrites any client-supplied value so it cannot be spoofed.
extern const char *const kMetaGrantedScopes;

}  // namespace CppMcp
