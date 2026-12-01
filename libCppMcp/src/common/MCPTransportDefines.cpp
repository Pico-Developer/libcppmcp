// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPTransportDefines.h"

namespace CppMcp {

const char *const kHeaderMcpProtocolVersion = "MCP-Protocol-Version";
const char *const kHeaderMcpMethod = "Mcp-Method";
const char *const kHeaderMcpName = "Mcp-Name";
const char *const kHeaderMcpParamPrefix = "Mcp-Param-";

const int kStdioReadTimeoutMs = 200;
const int kClientHttpConnectTimeoutSeconds = 30;
const int kClientHttpSendTimeoutSeconds = 30;
const int kClientHttpNotificationReceiveTimeoutSeconds = 30;
const size_t kStreamableHttpMaxHeaderBytes = 1u << 20;
const size_t kMcpMaxMessageBytes = 10u << 20;
const size_t kStreamableHttpMaxBodyBytes = kMcpMaxMessageBytes;

const char *const kMimeTextEventStream = "text/event-stream";
const char *const kMimeApplicationJson = "application/json";
const char *const kMimeApplicationJsonUtf8 = "application/json; charset=utf-8";
const char *const kAcceptPostValue = "application/json, text/event-stream";

const char *const kHeaderAccept = "Accept";
const char *const kHeaderAcceptPost = "Accept-Post";
const char *const kHeaderOrigin = "Origin";
const char *const kHeaderContentType = "Content-Type";

const char *const kMetaPrincipal = "io.modelcontextprotocol/internal/principal";
const char *const kMetaGrantedScopes =
    "io.modelcontextprotocol/internal/grantedScopes";

int toInt(HttpStatus status) { return static_cast<int>(status); }

}  // namespace CppMcp
