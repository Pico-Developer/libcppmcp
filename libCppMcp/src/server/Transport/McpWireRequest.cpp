// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace CppMcpServer {

int McpWireProtocol::clampListLimit(const jsoncons::json &params) {
  static constexpr int kMaxListLimit = 1000;
  int limit = CppMcp::kDefaultListPageSize;
  if (params.is_object() && params.contains("limit")) {
    limit = CppMcp::jsonValueToIntOr(
        params["limit"], CppMcp::kDefaultListPageSize, 0, kMaxListLimit);
  }
  if (limit <= 0) {
    limit = CppMcp::kDefaultListPageSize;
  }
  if (limit > kMaxListLimit) {
    limit = kMaxListLimit;
  }
  return limit;
}

std::string McpWireProtocol::encodeListCursor(int offset) {
  // MCP cursors are opaque to clients; prefix numeric offsets so callers cannot
  // treat them as raw indexes.
  return offset > 0 ? ("mcp-offset:" + std::to_string(offset)) : std::string();
}

bool McpWireProtocol::decodeListCursor(const jsoncons::json &params,
                                       int &offset, jsoncons::json &response) {
  offset = 0;
  if (!params.is_object() || !params.contains(CppMcp::kKeyCursor)) {
    return true;
  }
  if (!params[CppMcp::kKeyCursor].is_string()) {
    setInvalidParams(response,
                     "Invalid params: cursor must be an opaque "
                     "string returned by this server");
    return false;
  }
  const std::string cursor = params[CppMcp::kKeyCursor].as<std::string>();
  if (cursor.empty()) {
    return true;
  }
  static const std::string kPrefix = "mcp-offset:";
  if (cursor.rfind(kPrefix, 0) != 0) {
    setInvalidParams(response, "Invalid params: malformed cursor");
    return false;
  }
  try {
    const std::string raw = cursor.substr(kPrefix.size());
    size_t consumed = 0;
    const int parsed = std::stoi(raw, &consumed);
    // Cap the offset so list handlers can compute `startIndex + limit` without
    // signed overflow (limit is bounded by kMaxListLimit). Cursors are
    // server-generated, so a larger value is necessarily invalid.
    static constexpr int kMaxListOffset =
        std::numeric_limits<int>::max() - 1000;
    if (consumed != raw.size() || parsed < 0 || parsed > kMaxListOffset) {
      throw std::invalid_argument(CppMcp::kKeyCursor);
    }
    offset = parsed;
    return true;
  } catch (...) {
    setInvalidParams(response, "Invalid params: malformed cursor");
    return false;
  }
}

bool McpWireProtocol::decodePageWindow(const jsoncons::json &params,
                                       jsoncons::json &response, int &out_start,
                                       int &out_limit) {
  out_start = 0;
  if (!decodeListCursor(params, out_start, response)) {
    return false;
  }
  if (out_start < 0) {
    out_start = 0;
  }
  out_limit = clampListLimit(params);
  return true;
}

void McpWireProtocol::emitNextCursor(jsoncons::json &result, int start,
                                     int limit, int total) {
  if (start + limit < total) {
    result[CppMcp::kKeyNextCursor] = encodeListCursor(start + limit);
  }
}

bool McpWireProtocol::parseMrtrRetryInputs(
    const jsoncons::json &params, jsoncons::json &response,
    std::map<std::string, jsoncons::json> &out_input_responses,
    std::optional<std::string> &out_request_state) {
  out_input_responses.clear();
  out_request_state.reset();
  if (!params.is_object()) {
    return true;
  }
  // Both fields are optional but, when present, must be well-shaped
  // (mrtr.md Error Handling); malformed input is a protocol error (-32602).
  if (params.contains(CppMcp::kKeyInputResponses)) {
    const jsoncons::json &responses = params.at(CppMcp::kKeyInputResponses);
    if (!responses.is_object()) {
      setInvalidParams(response,
                       "Invalid params: inputResponses must be an object");
      return false;
    }
    for (const auto &member : responses.object_range()) {
      if (member.key().empty() || !member.value().is_object()) {
        setInvalidParams(
            response,
            "Invalid params: inputResponses entries require non-empty keys "
            "and object values");
        return false;
      }
      out_input_responses[std::string(member.key())] = member.value();
    }
  }
  if (params.contains(CppMcp::kKeyRequestState)) {
    const jsoncons::json &state = params.at(CppMcp::kKeyRequestState);
    if (!state.is_string()) {
      setInvalidParams(response,
                       "Invalid params: requestState must be a string");
      return false;
    }
    out_request_state = state.as<std::string>();
  }
  return true;
}

CppMcp::InputContext McpWireProtocol::makeInputContext(
    const WireRequestContext &ctx,
    const std::map<std::string, jsoncons::json> &input_responses,
    std::optional<std::string> request_state) {
  CppMcp::InputContext ictx;
  ictx.streamKey = CppMcp::jsonRpcIdToKey(ctx.id);
  ictx.principal = ctx.principal;
  ictx.requestId = CppMcp::requestIdFromJson(ctx.id);
  if (!ctx.progress_token.is_null()) {
    ictx.progressToken = CppMcp::progressTokenFromJson(ctx.progress_token);
  }
  for (const auto &entry : input_responses) {
    ictx.inputResponses_jsonObj.emplace(entry.first,
                                        CppMcp::jsonObjFromJson(entry.second));
  }
  ictx.requestState = std::move(request_state);
  ictx.clientCapabilities = ctx.client_capabilities;
  return ictx;
}

bool McpWireProtocol::writeInputRequiredResult(
    const CppMcp::InputRequiredResult &required,
    const CppMcp::InputContext &ctx, jsoncons::json &response,
    jsoncons::json &result) {
  const std::optional<jsoncons::json> converted =
      CppMcp::inputRequiredResultToJson(required, ctx.clientCapabilities);
  if (converted.has_value()) {
    result = *converted;
    return true;
  }
  setError(response, CppMcp::JsonRpcErrorCode::InternalError,
           "Application returned an invalid or unsupported input request");
  result = jsoncons::json::object();
  return false;
}

void McpWireProtocol::setError(jsoncons::json &response,
                               CppMcp::JsonRpcErrorCode code,
                               const std::string &message) {
  response[CppMcp::kKeyError][CppMcp::kKeyCode] = CppMcp::toInt(code);
  response[CppMcp::kKeyError][CppMcp::kKeyMessage] = message;
}

void McpWireProtocol::setInvalidParams(jsoncons::json &response,
                                       const std::string &message) {
  setError(response, CppMcp::JsonRpcErrorCode::InvalidParams, message);
}

void McpWireProtocol::setMissingRequiredClientCapability(
    jsoncons::json &response, const std::string &message,
    jsoncons::json required_capabilities) {
  setError(response, CppMcp::JsonRpcErrorCode::MissingRequiredClientCapability,
           message);
  response[CppMcp::kKeyError][CppMcp::kKeyData]["requiredCapabilities"] =
      std::move(required_capabilities);
}

bool McpWireProtocol::requireObjectParams(const jsoncons::json &request,
                                          jsoncons::json &params,
                                          jsoncons::json &response,
                                          const std::string &method_name) {
  if (!request.is_object() || !request.contains(CppMcp::kKeyParams) ||
      !request[CppMcp::kKeyParams].is_object()) {
    // MCP method params are structured objects; reject malformed params before
    // any json.value() access can throw.
    setInvalidParams(
        response, "Invalid params: " + method_name + " requires object params");
    return false;
  }
  params = request[CppMcp::kKeyParams];
  return true;
}

jsoncons::json McpWireProtocol::optionalObjectParams(
    const jsoncons::json &request, jsoncons::json &response,
    const std::string &method_name) {
  if (!request.is_object() || !request.contains(CppMcp::kKeyParams)) {
    return jsoncons::json::object();
  }
  if (!request[CppMcp::kKeyParams].is_object()) {
    // Optional params, when present, still have to be JSON objects in MCP
    // request schemas.
    setInvalidParams(response, "Invalid params: " + method_name +
                                   " params must be an object");
    return jsoncons::json(nullptr);
  }
  return request[CppMcp::kKeyParams];
}

bool McpWireProtocol::requireStringParam(const jsoncons::json &params,
                                         const std::string &key,
                                         jsoncons::json &response,
                                         const std::string &method_name) {
  if (!params.is_object() || !params.contains(key) ||
      !params[key].is_string()) {
    // Required string fields are validated before domain lookup so missing
    // fields don't masquerade as not-found errors.
    setInvalidParams(response, "Invalid params: " + method_name +
                                   " requires string '" + key + "'");
    return false;
  }
  return true;
}

}  // namespace CppMcpServer
