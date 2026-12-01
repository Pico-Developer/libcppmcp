// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/McpWireProtocol.h"

#include "private/common/MCPTransportDefines.h"
#include "private/server/Rpc/MCPJsonValidation.h"

#include "common/MCPDefines.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace CppMcpServer {

bool McpWireProtocol::ValidationResult::isValid() const { return ok; }

McpWireProtocol::ValidationResult McpWireProtocol::ValidationResult::valid() {
  return ValidationResult{true, {}};
}

McpWireProtocol::ValidationResult McpWireProtocol::ValidationResult::invalid(
    std::string message) {
  return ValidationResult{false, std::move(message)};
}

McpWireProtocol::ValidationResult McpWireProtocol::validateJsonRpcRequest(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return ValidationResult::invalid("JSON-RPC request must be an object");
  }
  if (value.get_value_or<std::string>(CppMcp::kKeyJsonRpc, std::string()) !=
      CppMcp::kJsonRpcVersion) {
    return ValidationResult::invalid("JSON-RPC version must be 2.0");
  }
  if (!value.contains(CppMcp::kKeyId) ||
      !CppMcp::isJsonRpcId(value[CppMcp::kKeyId])) {
    return ValidationResult::invalid(
        "JSON-RPC request id must be string or integer");
  }
  if (!value.contains(CppMcp::kKeyMethod) ||
      !value[CppMcp::kKeyMethod].is_string()) {
    return ValidationResult::invalid(
        "JSON-RPC request method must be a string");
  }
  if (value.contains(CppMcp::kKeyResult) || value.contains(CppMcp::kKeyError)) {
    return ValidationResult::invalid(
        "JSON-RPC request must not include response fields");
  }
  if (value.contains(CppMcp::kKeyParams) &&
      !value[CppMcp::kKeyParams].is_object()) {
    return ValidationResult::invalid(
        "JSON-RPC request params must be an object");
  }
  return ValidationResult::valid();
}

McpWireProtocol::ValidationResult McpWireProtocol::validateJsonRpcNotification(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return ValidationResult::invalid("JSON-RPC notification must be an object");
  }
  if (value.get_value_or<std::string>(CppMcp::kKeyJsonRpc, std::string()) !=
      CppMcp::kJsonRpcVersion) {
    return ValidationResult::invalid("JSON-RPC version must be 2.0");
  }
  if (value.contains(CppMcp::kKeyId)) {
    return ValidationResult::invalid(
        "JSON-RPC notification must not include id");
  }
  if (!value.contains(CppMcp::kKeyMethod) ||
      !value[CppMcp::kKeyMethod].is_string()) {
    return ValidationResult::invalid(
        "JSON-RPC notification method must be a string");
  }
  if (value.contains(CppMcp::kKeyResult) || value.contains(CppMcp::kKeyError)) {
    return ValidationResult::invalid(
        "JSON-RPC notification must not include response fields");
  }
  if (value.contains(CppMcp::kKeyParams) &&
      !value[CppMcp::kKeyParams].is_object()) {
    return ValidationResult::invalid(
        "JSON-RPC notification params must be an object");
  }
  return ValidationResult::valid();
}

McpWireProtocol::ValidationResult McpWireProtocol::validateJsonRpcResponse(
    const jsoncons::json &value) {
  if (!value.is_object()) {
    return ValidationResult::invalid("JSON-RPC response must be an object");
  }
  if (value.get_value_or<std::string>(CppMcp::kKeyJsonRpc, std::string()) !=
      CppMcp::kJsonRpcVersion) {
    return ValidationResult::invalid("JSON-RPC version must be 2.0");
  }
  if (!value.contains(CppMcp::kKeyId) ||
      !CppMcp::isJsonRpcId(value[CppMcp::kKeyId])) {
    return ValidationResult::invalid(
        "JSON-RPC response id must be string or integer");
  }
  if (value.contains(CppMcp::kKeyMethod)) {
    return ValidationResult::invalid(
        "JSON-RPC response must not include method");
  }

  const bool has_result = value.contains(CppMcp::kKeyResult);
  const bool has_error = value.contains(CppMcp::kKeyError);
  if (has_result == has_error) {
    return ValidationResult::invalid(
        "JSON-RPC response must contain exactly one of result or error");
  }
  if (has_result) {
    if (!value[CppMcp::kKeyResult].is_object()) {
      return ValidationResult::invalid(
          "JSON-RPC response result must be an object");
    }
    return ValidationResult::valid();
  }

  const auto &error = value[CppMcp::kKeyError];
  if (!error.is_object()) {
    return ValidationResult::invalid(
        "JSON-RPC response error must be an object");
  }
  if (!error.contains(CppMcp::kKeyCode) ||
      !(error[CppMcp::kKeyCode].is_int64() ||
        error[CppMcp::kKeyCode].is_uint64())) {
    return ValidationResult::invalid(
        "JSON-RPC response error.code must be an integer");
  }
  if (!error.contains(CppMcp::kKeyMessage) ||
      !error[CppMcp::kKeyMessage].is_string()) {
    return ValidationResult::invalid(
        "JSON-RPC response error.message must be a string");
  }
  return ValidationResult::valid();
}

McpWireProtocol::ValidationResult McpWireProtocol::validateJsonRpcMessage(
    const jsoncons::json &value, JsonRpcMessageKind *kind) {
  if (!value.is_object()) {
    return ValidationResult::invalid("JSON-RPC message must be an object");
  }

  if (value.contains(CppMcp::kKeyMethod)) {
    if (value.contains(CppMcp::kKeyId)) {
      if (kind) {
        *kind = JsonRpcMessageKind::Request;
      }
      return validateJsonRpcRequest(value);
    }
    if (kind) {
      *kind = JsonRpcMessageKind::Notification;
    }
    return validateJsonRpcNotification(value);
  }

  if (value.contains(CppMcp::kKeyResult) || value.contains(CppMcp::kKeyError)) {
    if (kind) {
      *kind = JsonRpcMessageKind::Response;
    }
    return validateJsonRpcResponse(value);
  }

  return ValidationResult::invalid(
      "JSON-RPC message must be a request, notification, or response");
}

bool McpWireProtocol::isJsonRpcRequest(const jsoncons::json &value) {
  return validateJsonRpcRequest(value).isValid();
}

bool McpWireProtocol::isJsonRpcNotification(const jsoncons::json &value) {
  return validateJsonRpcNotification(value).isValid();
}

bool McpWireProtocol::isJsonRpcResponse(const jsoncons::json &value) {
  return validateJsonRpcResponse(value).isValid();
}

bool McpWireProtocol::looksLikeJsonRpcResponse(const jsoncons::json &value) {
  return value.is_object() && value.contains(CppMcp::kKeyId) &&
         !value.contains(CppMcp::kKeyMethod) &&
         (value.contains(CppMcp::kKeyResult) ||
          value.contains(CppMcp::kKeyError));
}

std::string McpWireProtocol::jsonRpcIdKeyOrEmpty(const jsoncons::json &value) {
  // Accept either a bare JSON-RPC id or a full message object carrying `id`.
  const jsoncons::json &id =
      (value.is_object() && value.contains(CppMcp::kKeyId))
          ? value.at(CppMcp::kKeyId)
          : value;
  return CppMcp::isJsonRpcId(id) ? CppMcp::jsonRpcIdToKey(id) : std::string();
}

jsoncons::json McpWireProtocol::stampPrincipal(const jsoncons::json &request,
                                               const std::string &principal) {
  return stampAuthContext(request, principal, {});
}

jsoncons::json McpWireProtocol::stampAuthContext(
    const jsoncons::json &request, const std::string &principal,
    const std::vector<std::string> &granted_scopes) {
  if (!request.is_object()) {
    return request;
  }
  jsoncons::json out = request;
  const bool has_scopes = !granted_scopes.empty();
  if (principal.empty() && !has_scopes) {
    // No auth context to stamp: only erase spoofed keys if params._meta already
    // exists; do not create empty params/_meta for requests that lack them.
    if (out.contains(CppMcp::kKeyParams) &&
        out[CppMcp::kKeyParams].is_object()) {
      jsoncons::json &params = out[CppMcp::kKeyParams];
      if (params.contains(CppMcp::kKeyMeta) &&
          params[CppMcp::kKeyMeta].is_object()) {
        params[CppMcp::kKeyMeta].erase(CppMcp::kMetaPrincipal);
        params[CppMcp::kKeyMeta].erase(CppMcp::kMetaGrantedScopes);
      }
    }
    return out;
  }
  // Have auth context to stamp: create params/_meta if needed to hold it.
  jsoncons::json &params = out[CppMcp::kKeyParams];
  if (!params.is_object()) {
    params = jsoncons::json(jsoncons::json_object_arg);
  }
  jsoncons::json &meta = params[CppMcp::kKeyMeta];
  if (!meta.is_object()) {
    meta = jsoncons::json(jsoncons::json_object_arg);
  }
  // Always overwrite: a client must never be able to assert its own principal
  // or granted scopes.
  if (principal.empty()) {
    meta.erase(CppMcp::kMetaPrincipal);
  } else {
    meta[CppMcp::kMetaPrincipal] = principal;
  }
  if (has_scopes) {
    jsoncons::json arr(jsoncons::json_array_arg);
    for (const std::string &s : granted_scopes) {
      arr.push_back(s);
    }
    meta[CppMcp::kMetaGrantedScopes] = std::move(arr);
  } else {
    meta.erase(CppMcp::kMetaGrantedScopes);
  }
  return out;
}

McpWireProtocol::IncomingJsonRpcPreflight &McpWireProtocol::rejectPreflight(
    IncomingJsonRpcPreflight &preflight, jsoncons::json response,
    std::string message) {
  preflight.action = IncomingJsonRpcAction::RejectWithError;
  preflight.wants_response = true;
  preflight.error_response = std::move(response);
  preflight.validation_message = std::move(message);
  return preflight;
}

McpWireProtocol::IncomingJsonRpcPreflight &McpWireProtocol::dropPreflight(
    IncomingJsonRpcPreflight &preflight, std::string message) {
  preflight.action = IncomingJsonRpcAction::DropNoResponse;
  preflight.wants_response = false;
  preflight.error_response = nullptr;
  preflight.validation_message = std::move(message);
  return preflight;
}

McpWireProtocol::IncomingJsonRpcPreflight
McpWireProtocol::preflightIncomingJsonRpcMessage(const jsoncons::json &value) {
  IncomingJsonRpcPreflight preflight;
  preflight.has_id = value.is_object() && value.contains(CppMcp::kKeyId);
  preflight.id =
      preflight.has_id ? value[CppMcp::kKeyId] : jsoncons::json(nullptr);

  if (!value.is_object()) {
    return rejectPreflight(
        preflight, makeInvalidRequestResponse(nullptr, "Invalid Request"),
        "Invalid Request");
  }

  if (looksLikeJsonRpcResponse(value)) {
    return rejectPreflight(
        preflight,
        makeInvalidRequestResponse(
            responseIdOrNull(value[CppMcp::kKeyId]),
            "Invalid Request: clients must not send JSON-RPC responses"),
        "Invalid Request: clients must not send JSON-RPC responses");
  }

  if (value.contains(CppMcp::kKeyMethod)) {
    if (preflight.has_id) {
      auto validation = validateJsonRpcRequest(value);
      if (!validation.isValid()) {
        return rejectPreflight(
            preflight,
            makeInvalidRequestResponse(responseIdOrNull(value[CppMcp::kKeyId]),
                                       "Invalid Request"),
            "Invalid Request");
      }

      preflight.id_key = jsonRpcIdKeyOrEmpty(value[CppMcp::kKeyId]);
      if (preflight.id_key.empty()) {
        return rejectPreflight(
            preflight,
            makeInvalidRequestResponse(nullptr, "Invalid Request: invalid id"),
            "Invalid Request: invalid id");
      }

      preflight.action = IncomingJsonRpcAction::DispatchExpectResponse;
      preflight.kind = JsonRpcMessageKind::Request;
      preflight.wants_response = true;
      preflight.id = value[CppMcp::kKeyId];
      return preflight;
    }

    auto validation = validateJsonRpcNotification(value);
    if (!validation.isValid()) {
      return dropPreflight(preflight, "Invalid Request");
    }

    preflight.action = IncomingJsonRpcAction::DispatchNoResponse;
    preflight.kind = JsonRpcMessageKind::Notification;
    preflight.wants_response = false;
    return preflight;
  }

  return rejectPreflight(
      preflight,
      makeInvalidRequestResponse(preflight.has_id
                                     ? responseIdOrNull(value[CppMcp::kKeyId])
                                     : jsoncons::json(nullptr),
                                 "Invalid Request"),
      "Invalid Request");
}

jsoncons::json McpWireProtocol::makeJsonRpcErrorResponse(
    const jsoncons::json &id, CppMcp::JsonRpcErrorCode code,
    const std::string &message) {
  jsoncons::json response(jsoncons::json_object_arg);
  response[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  response[CppMcp::kKeyId] = id;
  setError(response, code, message);
  return response;
}

jsoncons::json McpWireProtocol::makeJsonRpcSuccessResponse(
    const jsoncons::json &id, jsoncons::json result) {
  jsoncons::json response(jsoncons::json_object_arg);
  response[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  response[CppMcp::kKeyId] = id;
  response[CppMcp::kKeyResult] = std::move(result);
  return response;
}

jsoncons::json McpWireProtocol::makeParseErrorResponse(
    const std::string &message) {
  return makeJsonRpcErrorResponse(nullptr, CppMcp::JsonRpcErrorCode::ParseError,
                                  message);
}

jsoncons::json McpWireProtocol::makeInvalidRequestResponse(
    const jsoncons::json &id, const std::string &message) {
  return makeJsonRpcErrorResponse(id, CppMcp::JsonRpcErrorCode::InvalidRequest,
                                  message);
}

jsoncons::json McpWireProtocol::makeInvalidParamsResponse(
    const jsoncons::json &id, const std::string &message) {
  return makeJsonRpcErrorResponse(id, CppMcp::JsonRpcErrorCode::InvalidParams,
                                  message);
}

jsoncons::json McpWireProtocol::makeInternalErrorResponse(
    const jsoncons::json &id, const std::string &message) {
  return makeJsonRpcErrorResponse(id, CppMcp::JsonRpcErrorCode::InternalError,
                                  message);
}

jsoncons::json McpWireProtocol::makeMethodNotFoundResponse(
    const jsoncons::json &id, const std::string &method) {
  return makeJsonRpcErrorResponse(id, CppMcp::JsonRpcErrorCode::MethodNotFound,
                                  "Method not found: " + method);
}

jsoncons::json McpWireProtocol::makeServerErrorResponse(
    const jsoncons::json &id, const std::string &message) {
  return makeJsonRpcErrorResponse(id, CppMcp::JsonRpcErrorCode::ServerError,
                                  message);
}

jsoncons::json McpWireProtocol::responseIdOrNull(const jsoncons::json &value) {
  return CppMcp::isJsonRpcId(value) ? value : jsoncons::json(nullptr);
}

jsoncons::json McpWireProtocol::extractProgressToken(
    const jsoncons::json &request) {
  // Progress tokens live under params._meta.progressToken and must be a string
  // or integer
  // -- basic/utilities/progress.md; drop anything that is not a valid token.
  // Walk the path by pointer so no intermediate object is copied.
  const jsoncons::json *params =
      CppMcp::findMember(request, CppMcp::kKeyParams);
  if (params == nullptr) {
    return jsoncons::json(nullptr);
  }
  const jsoncons::json *meta = CppMcp::findMember(*params, CppMcp::kKeyMeta);
  if (meta == nullptr) {
    return jsoncons::json(nullptr);
  }
  const jsoncons::json *token =
      CppMcp::findMember(*meta, CppMcp::kKeyProgressToken);
  if (token == nullptr || !CppMcp::isProgressToken(*token)) {
    return jsoncons::json(nullptr);
  }
  return *token;
}

bool McpWireProtocol::isNotificationMethod(const std::string &method) {
  // MCP notifications use the reserved `notifications/` method prefix --
  // basic.md (JSON-RPC notifications).
  return method.rfind("notifications/", 0) == 0;
}

jsoncons::json McpWireProtocol::finalizeResponseEnvelope(
    const jsoncons::json &request, jsoncons::json response,
    jsoncons::json result) {
  const jsoncons::json response_id =
      request.contains(CppMcp::kKeyId) && !request[CppMcp::kKeyId].is_null()
          ? request[CppMcp::kKeyId]
          : jsoncons::json(nullptr);
  if (response.contains(CppMcp::kKeyError)) {
    const jsoncons::json &error = response[CppMcp::kKeyError];
    if (!error.is_object() || !error.contains(CppMcp::kKeyCode) ||
        !(error[CppMcp::kKeyCode].is_int64() ||
          error[CppMcp::kKeyCode].is_uint64()) ||
        !error.contains(CppMcp::kKeyMessage) ||
        !error[CppMcp::kKeyMessage].is_string()) {
      return makeInternalErrorResponse(
          response_id, "Request handler returned a malformed error");
    }
    jsoncons::json envelope(jsoncons::json_object_arg);
    envelope[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
    envelope[CppMcp::kKeyId] = response_id;
    envelope[CppMcp::kKeyError] = error;
    return envelope;
  }

  if (response.contains(CppMcp::kKeyResult)) {
    result = response[CppMcp::kKeyResult];
  }
  if (!result.is_object()) {
    return makeInternalErrorResponse(
        response_id, "Request handler returned a non-object result");
  }
  stampCompleteResultType(result);
  return makeJsonRpcSuccessResponse(response_id, std::move(result));
}

void McpWireProtocol::stampCompleteResultType(jsoncons::json &result) {
  // Every success Result MUST carry a `resultType` discriminator (schema.ts
  // Result.resultType). Default an un-discriminated object result to
  // "complete"; never overwrite an explicit discriminator ("task",
  // "input_required", or an already-set "complete").
  if (!result.is_object()) {
    return;
  }
  if (result.contains(CppMcp::kKeyResultType)) {
    return;
  }
  result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
}

void McpWireProtocol::applyCacheHints(jsoncons::json &result, int64_t ttl_ms,
                                      const std::string &cache_scope) {
  // SEP-2549: cacheable complete results MUST carry ttlMs (>=0) and cacheScope
  // ("public"/"private"). Callers must not apply these to input_required
  // results or MRTR retries. Do not overwrite values a handler already set.
  if (!result.is_object()) {
    return;
  }
  const jsoncons::json *ttl = CppMcp::findMember(result, "ttlMs");
  if (ttl == nullptr || !(ttl->is_int64() || ttl->is_uint64()) ||
      (ttl->is_int64() && ttl->as<int64_t>() < 0)) {
    result["ttlMs"] = ttl_ms < 0 ? 0 : ttl_ms;
  }
  const jsoncons::json *scope = CppMcp::findMember(result, "cacheScope");
  if (scope == nullptr || !scope->is_string() ||
      (scope->as<std::string>() != "public" &&
       scope->as<std::string>() != "private")) {
    result["cacheScope"] = cache_scope == "private" ? "private" : "public";
  }
}

jsoncons::json McpWireProtocol::makeOutgoingNotification(
    const std::string &method, const jsoncons::json &params) {
  jsoncons::json message;
  message[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  message[CppMcp::kKeyMethod] = method;
  if (!params.is_null()) {
    message[CppMcp::kKeyParams] = params;
  }
  return message;
}

bool McpWireProtocol::advertisesListChanged(const jsoncons::json &caps,
                                            const std::string &capability_key) {
  if (capability_key.empty()) {
    return true;
  }
  if (!caps.is_object() || !caps.contains(capability_key) ||
      !caps[capability_key].is_object()) {
    return false;
  }
  const auto &cap = caps[capability_key];
  return cap.contains("listChanged") && cap["listChanged"].is_bool() &&
         cap["listChanged"].as<bool>();
}

}  // namespace CppMcpServer
