// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"
#include "private/server/Handler/WireRequestContext.h"

#include "common/MCPDefines.h"
#include "common/MRTR.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Stateless helpers for MCP/JSON-RPC wire-shape validation and
 * construction.
 *
 * Not a method handler: this is a utility of static functions used to validate,
 * classify, and build JSON-RPC/MCP messages. Transports use it before
 * dispatching incoming requests/notifications; method handlers reuse the
 * content-block checks before emitting provider-supplied MCP payloads.
 */
class McpWireProtocol {
 public:
  enum class JsonRpcMessageKind : std::uint8_t {
    Request,
    Notification,
    Response,
  };

  enum class IncomingJsonRpcAction : std::uint8_t {
    DispatchNoResponse,
    DispatchExpectResponse,
    DropNoResponse,
    RejectWithError,
  };

  struct ValidationResult {
    bool ok = false;
    std::string message;

    bool isValid() const;
    static ValidationResult valid();
    static ValidationResult invalid(std::string message);
  };

  struct IncomingJsonRpcPreflight {
    IncomingJsonRpcAction action = IncomingJsonRpcAction::RejectWithError;
    JsonRpcMessageKind kind = JsonRpcMessageKind::Request;
    bool wants_response = false;
    bool has_id = false;
    jsoncons::json id = nullptr;
    std::string id_key;
    jsoncons::json error_response = jsoncons::json(nullptr);
    std::string validation_message;
  };

  static ValidationResult validateJsonRpcRequest(const jsoncons::json &value);
  static ValidationResult validateJsonRpcNotification(
      const jsoncons::json &value);
  static ValidationResult validateJsonRpcResponse(const jsoncons::json &value);
  static ValidationResult validateJsonRpcMessage(
      const jsoncons::json &value, JsonRpcMessageKind *kind = nullptr);

  static bool isJsonRpcRequest(const jsoncons::json &value);
  static bool isJsonRpcNotification(const jsoncons::json &value);
  static bool isJsonRpcResponse(const jsoncons::json &value);

  static bool looksLikeJsonRpcResponse(const jsoncons::json &value);
  static std::string jsonRpcIdKeyOrEmpty(const jsoncons::json &value);
  static IncomingJsonRpcPreflight preflightIncomingJsonRpcMessage(
      const jsoncons::json &value);

  static jsoncons::json makeJsonRpcErrorResponse(const jsoncons::json &id,
                                                 CppMcp::JsonRpcErrorCode code,
                                                 const std::string &message);
  static jsoncons::json makeJsonRpcSuccessResponse(const jsoncons::json &id,
                                                   jsoncons::json result);
  static jsoncons::json makeParseErrorResponse(
      const std::string &message = "Parse error");
  static jsoncons::json makeInvalidRequestResponse(
      const jsoncons::json &id, const std::string &message = "Invalid Request");
  static jsoncons::json makeInvalidParamsResponse(
      const jsoncons::json &id, const std::string &message = "Invalid params");
  static jsoncons::json makeInternalErrorResponse(const jsoncons::json &id,
                                                  const std::string &message);
  static jsoncons::json makeMethodNotFoundResponse(const jsoncons::json &id,
                                                   const std::string &method);
  static jsoncons::json makeServerErrorResponse(const jsoncons::json &id,
                                                const std::string &message);
  static jsoncons::json responseIdOrNull(const jsoncons::json &value);

  static ValidationResult validateContentBlock(const jsoncons::json &value);
  static bool isContentBlock(const jsoncons::json &value);
  static bool isValidBase64String(const std::string &s);

  // Pure MCP/JSON-RPC wire-shape helpers (depend only on the message, not
  // server state).
  static jsoncons::json extractProgressToken(const jsoncons::json &request);
  static bool isNotificationMethod(const std::string &method);
  static jsoncons::json finalizeResponseEnvelope(const jsoncons::json &request,
                                                 jsoncons::json response,
                                                 jsoncons::json result);
  // Ensures a success result object carries a `resultType` discriminator,
  // defaulting to "complete" when absent. Never overwrites an explicit
  // discriminator ("task"/"input_required"/"complete"). No-op for non-objects.
  static void stampCompleteResultType(jsoncons::json &result);

  // Adds SEP-2549 caching hints (`ttlMs` >= 0, `cacheScope`) to a cacheable
  // complete result. Never overwrites values a handler already set. Callers
  // MUST NOT apply this to `input_required` results or MRTR retries.
  static void applyCacheHints(jsoncons::json &result, int64_t ttl_ms,
                              const std::string &cache_scope);
  static jsoncons::json makeOutgoingNotification(const std::string &method,
                                                 const jsoncons::json &params);
  static bool advertisesListChanged(const jsoncons::json &caps,
                                    const std::string &capability_key);

  static int clampListLimit(const jsoncons::json &params);
  static std::string encodeListCursor(int offset);
  static bool decodeListCursor(const jsoncons::json &params, int &offset,
                               jsoncons::json &response);

  // Decodes the pagination window (start offset + clamped limit) from a list
  // request's params. Returns false and populates `response` with an
  // InvalidParams error when the cursor is malformed. On success `out_start`
  // and `out_limit` describe the page to serve.
  static bool decodePageWindow(const jsoncons::json &params,
                               jsoncons::json &response, int &out_start,
                               int &out_limit);
  // Emits `nextCursor` into `result` when more items remain after the served
  // page (start + limit < total). No-op otherwise.
  static void emitNextCursor(jsoncons::json &result, int start, int limit,
                             int total);

  // Parses the optional MRTR retry inputs (`inputResponses` map + opaque
  // `requestState`) from a request's params. Returns false and fills `response`
  // with an InvalidParams error when either field is present but malformed.
  static bool parseMrtrRetryInputs(
      const jsoncons::json &params, jsoncons::json &response,
      std::map<std::string, jsoncons::json> &out_input_responses,
      std::optional<std::string> &out_request_state);

  // Builds a per-call MRTR InputContext from the request context and any retry
  // inputs. Populates typed request/progress identifiers and the client
  // capability snapshot read from the request metadata.
  static CppMcp::InputContext makeInputContext(
      const WireRequestContext &ctx,
      const std::map<std::string, jsoncons::json> &input_responses,
      std::optional<std::string> request_state);

  // Converts one typed MRTR continuation to wire JSON. Invalid application
  // output, malformed custom requests, or requests unsupported by the current
  // client produce a deterministic InternalError.
  static bool writeInputRequiredResult(
      const CppMcp::InputRequiredResult &required,
      const CppMcp::InputContext &ctx, jsoncons::json &response,
      jsoncons::json &result);

  // Sets `response.error` in place to the given code + message (does not build
  // a full JSON-RPC envelope; the dispatcher finalizes id/jsonrpc later).
  static void setError(jsoncons::json &response, CppMcp::JsonRpcErrorCode code,
                       const std::string &message);
  static void setInvalidParams(jsoncons::json &response,
                               const std::string &message);
  static void setMissingRequiredClientCapability(
      jsoncons::json &response, const std::string &message,
      jsoncons::json required_capabilities);
  static bool requireObjectParams(const jsoncons::json &request,
                                  jsoncons::json &params,
                                  jsoncons::json &response,
                                  const std::string &method_name);
  static jsoncons::json optionalObjectParams(const jsoncons::json &request,
                                             jsoncons::json &response,
                                             const std::string &method_name);
  static bool requireStringParam(const jsoncons::json &params,
                                 const std::string &key,
                                 jsoncons::json &response,
                                 const std::string &method_name);

  // Stamps the authenticated principal into a copy of the inbound request's
  // `params._meta` (server-internal key), so dispatch can read it from the
  // WireRequestContext. Any client-supplied value for the key is overwritten;
  // an empty principal removes it. Returns the request unchanged when it is not
  // a request/notification object.
  static jsoncons::json stampPrincipal(const jsoncons::json &request,
                                       const std::string &principal);

  // Like stampPrincipal but also stamps the token's granted scopes under a
  // server-internal `_meta` key. Both are always overwritten so the client
  // cannot spoof them. An empty principal + empty scopes erases both keys (only
  // when params._meta already exists).
  static jsoncons::json stampAuthContext(
      const jsoncons::json &request, const std::string &principal,
      const std::vector<std::string> &granted_scopes);

 private:
  static ValidationResult validateOptionalMetaAndAnnotations(
      const jsoncons::json &value);
  // Marks `preflight` as a rejection carrying `response`/`message` and returns
  // it.
  static IncomingJsonRpcPreflight &rejectPreflight(
      IncomingJsonRpcPreflight &preflight, jsoncons::json response,
      std::string message);
  static IncomingJsonRpcPreflight &dropPreflight(
      IncomingJsonRpcPreflight &preflight, std::string message);
};

}  // namespace CppMcpServer
