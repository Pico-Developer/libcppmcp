// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MCPTypes.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Per-request context for the stateless MCP protocol (SEP-2575).
 *
 * Every request carries its own protocol version and client capabilities in
 * `_meta`; client info is optional. The dispatcher parses them once and
 * threads this context to handlers. Protocol state is request-scoped.
 */
struct RequestContext {
  /** JSON-RPC method name, e.g. `tools/call`. */
  std::string method;
  /** Internal response-stream key derived from the request id. */
  std::string streamKey;
  /** JSON-RPC request id; absent for notifications. */
  std::optional<CppMcp::RequestId> requestId;
  /** Optional `_meta.progressToken`. */
  std::optional<CppMcp::ProgressToken> progressToken;

  /** Negotiated protocol version from `_meta` (required on every request). */
  std::string protocolVersion;
  /** Optional typed `_meta` clientInfo implementation metadata. */
  std::optional<CppMcp::Implementation> clientInfo;
  /** `_meta` clientCapabilities for THIS request. */
  CppMcp::ClientCapabilities clientCapabilities;
  /** Optional per-request log level (`_meta.logLevel`). */
  std::optional<CppMcp::LogLevel> logLevel;
  /**
   * Unknown or extension-defined request metadata keyed by `_meta` name.
   *
   * Standard fields represented by the typed members above and trusted
   * transport-only principal/scope fields are excluded. Each value contains
   * one complete serialized JSON value.
   */
  std::map<std::string, std::string> additionalMeta_jsonval;

  /** Authenticated principal (empty when unauthenticated). */
  std::string principal;

  /**
   * Scopes granted by the presented access token (empty when unauthenticated
   * or when no scopes were granted). Populated server-side from the validated
   * token; handlers and authorization logic may consult it for per-method or
   * per-object scope checks.
   */
  std::vector<std::string> grantedScopes;

  /**
   * @brief Returns true when the granted scopes include `scope`.
   * @param scope Scope value to find.
   * @return True when the scope is present.
   */
  bool hasScope(const std::string &scope) const;

  /**
   * @brief Returns true when the client declared the named extension in
   * `clientCapabilities.extensions`.
   * @param id Extension identifier.
   * @return True when the extension is declared.
   */
  bool hasExtension(const std::string &id) const;

  /**
   * @brief Returns true when the client declared a top-level capability key
   * (e.g. `sampling`, `elicitation`, `roots`) as an object.
   * @param key Capability key.
   * @return True when the capability is declared as an object.
   */
  bool hasCapability(const char *key) const;

  /**
   * @brief Reports whether this request declared the `roots` capability.
   * @return True when roots input may be requested.
   */
  bool clientSupportsRoots() const;

  /**
   * @brief Reports whether this request declared the `sampling` capability.
   * @return True when sampling input may be requested.
   */
  bool clientSupportsSampling() const;

  /**
   * @brief Reports whether this request declared `sampling.tools`.
   * @return True when sampling may use Tools.
   */
  bool clientSupportsSamplingTools() const;

  /**
   * @brief Reports whether this request declared the `elicitation` capability.
   * @return True when elicitation input may be requested.
   */
  bool clientSupportsElicitation() const;

  /**
   * @brief Reports whether this request declared the tasks extension
   * (`io.modelcontextprotocol/tasks`).
   * @return True when Task-augmented execution may be used.
   */
  bool clientSupportsTasks() const;
};

}  // namespace CppMcpServer
