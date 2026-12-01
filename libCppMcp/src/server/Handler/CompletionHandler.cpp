// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/CompletionHandler.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/CompletionProvider.h"

#include <algorithm>
#include <exception>

namespace CppMcpServer {

// CompletionHandler: Lifecycle
// ============================================================================

CompletionHandler::CompletionHandler()
    : WireMethodHandler(
          {CppMcp::toString(CppMcp::MethodNames::CompletionComplete)}),
      registry_(this) {}

CompletionHandler::~CompletionHandler() = default;

bool CompletionHandler::handle(const WireRequestContext &ctx,
                               const jsoncons::json &request,
                               jsoncons::json &response,
                               jsoncons::json &result) {
  return handleComplete(ctx, request, response, result);
}

// CompletionHandler: JSON-RPC dispatch
// ============================================================================

bool CompletionHandler::handleComplete(const WireRequestContext &ctx,
                                       const jsoncons::json &request,
                                       jsoncons::json &response,
                                       jsoncons::json &result) {
  const std::string method =
      CppMcp::toString(CppMcp::MethodNames::CompletionComplete);

  // params must be an object -- server/utilities/completion.md
  // (CompleteRequest).
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(request, params, response,
                                            method)) {
    return true;
  }

  // ref is a PromptReference or ResourceReference; validate type + key field
  // before registry lookup so malformed params are -32602, not "not found".
  if (!params.contains("ref") || !params["ref"].is_object()) {
    McpWireProtocol::setInvalidParams(response,
                                      "Invalid params: missing 'ref' object");
    return true;
  }
  const jsoncons::json &ref = params["ref"];
  const std::string refType =
      ref.get_value_or<std::string>("type", std::string());

  const auto parsedKind = CppMcp::parseCompletionRefKind(refType);
  if (!parsedKind) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: ref.type must be 'ref/prompt' or 'ref/resource'");
    return true;
  }
  const CppMcp::CompletionRefKind kind = *parsedKind;
  std::string refKey;
  switch (kind) {
    case CppMcp::CompletionRefKind::Prompt:
      if (!ref.contains("name") || !ref["name"].is_string()) {
        McpWireProtocol::setInvalidParams(
            response, "Invalid params: ref/prompt requires string 'name'");
        return true;
      }
      refKey = ref["name"].as<std::string>();
      break;
    case CppMcp::CompletionRefKind::Resource:
      if (!ref.contains("uri") || !ref["uri"].is_string() ||
          !CppMcp::isValidUriTemplate(ref["uri"].as<std::string>())) {
        McpWireProtocol::setInvalidParams(
            response,
            "Invalid params: ref/resource requires a valid URI template");
        return true;
      }
      refKey = ref["uri"].as<std::string>();
      break;
  }

  // argument carries the name being completed and its current value.
  if (!params.contains("argument") || !params["argument"].is_object()) {
    McpWireProtocol::setInvalidParams(
        response, "Invalid params: missing 'argument' object");
    return true;
  }
  const jsoncons::json &argument = params["argument"];
  if (!argument.contains("name") || !argument["name"].is_string() ||
      !argument.contains("value") || !argument["value"].is_string()) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: argument requires string 'name' and 'value'");
    return true;
  }
  const std::string argName = argument["name"].as<std::string>();
  const std::string argValue = argument["value"].as<std::string>();

  // Optional context.arguments maps already-resolved argument names to values.
  std::map<std::string, std::string> contextArgs;
  if (params.contains("context")) {
    if (!params["context"].is_object()) {
      McpWireProtocol::setInvalidParams(
          response, "Invalid params: 'context' must be an object");
      return true;
    }
    if (params["context"].contains("arguments")) {
      if (!CppMcpServer::isStringMap(params["context"]["arguments"])) {
        McpWireProtocol::setInvalidParams(
            response,
            "Invalid params: context.arguments must map names to strings");
        return true;
      }
      for (const auto &member : params["context"]["arguments"].object_range()) {
        contextArgs.emplace(std::string(member.key()),
                            member.value().as<std::string>());
      }
    }
  }

  // Resolve a provider for the ref kind + key.
  const std::shared_ptr<CompletionProvider> match =
      registry_.findIf([&](const CompletionProvider &p) {
        return p.getRefKind() == kind && p.getReference() == refKey;
      });

  if (!match) {
    // Unknown prompt name / resource uri -- server/utilities/completion.md
    // (SHOULD return -32602 Invalid params for invalid prompt name).
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: no completion provider for ref '" + refKey + "'");
    return true;
  }

  CppMcp::CompletionResult cr;
  try {
    cr = match->complete(ctx.principal, argName, argValue, contextArgs);
  } catch (const std::exception &) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Completion provider failed");
    return true;
  }

  // Enforce the MCP 100-value cap -- server/utilities/completion.md (Maximum
  // 100 items per response).
  const std::size_t available_values = cr.values.size();
  if (cr.total.has_value() &&
      (*cr.total < 0 ||
       *cr.total < static_cast<std::int64_t>(available_values))) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Completion provider returned an invalid total");
    return true;
  }
  const bool truncated = cr.values.size() > CppMcp::kMaxCompletionValues;
  bool hasMore = truncated;
  if (truncated) {
    cr.values.resize(CppMcp::kMaxCompletionValues);
  }
  // A provider MAY assert hasMore, but it MUST NOT mask a truncation: if we cut
  // the list to 100, there are definitely more results regardless of the
  // provider's flag. See server/utilities/completion.md.
  if (cr.hasMore.has_value()) {
    hasMore = *cr.hasMore || truncated;
  }
  cr.hasMore = hasMore;

  const std::optional<jsoncons::json> serialized =
      CppMcp::completionResultToJson(cr);
  if (!serialized.has_value()) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Completion provider returned an invalid result");
    return true;
  }
  result = *serialized;
  return true;
}

// CompletionHandler: Registry APIs
// ============================================================================

bool CompletionHandler::registerCompletionProvider(
    std::shared_ptr<CompletionProvider> provider) {
  if (!provider) {
    return false;
  }
  const std::string key = CompletionProvider::objectKey(*provider);
  if (key.empty() ||
      (provider->getRefKind() == CppMcp::CompletionRefKind::Resource &&
       !CppMcp::isValidUriTemplate(provider->getReference()))) {
    return false;
  }
  std::shared_ptr<CompletionProvider> registered = registry_.addIfAbsent(
      std::move(provider), [&key](const CompletionProvider &existing) {
        return CompletionProvider::objectKey(existing) == key;
      });
  if (!registered) {
    return false;
  }
  if (registered->getRateLimitRule().has_value()) {
    getServer().rateLimiter().setObjectRule(
        CppMcp::toString(CppMcp::MethodNames::CompletionComplete), key,
        *registered->getRateLimitRule());
  }
  // No notifications/*/list_changed exists for completions in MCP, so registry
  // mutation does not broadcast.
  return true;
}

bool CompletionHandler::unregisterCompletionProvider(
    const std::shared_ptr<CompletionProvider> &provider) {
  return onProviderRemoved(registry_.removeByInstance(provider));
}

bool CompletionHandler::onProviderRemoved(
    const std::shared_ptr<CompletionProvider> &removed) {
  if (!removed) {
    return false;
  }
  const std::string key = CompletionProvider::objectKey(*removed);
  if (!key.empty()) {
    getServer().rateLimiter().removeObjectRule(
        CppMcp::toString(CppMcp::MethodNames::CompletionComplete), key);
  }
  return true;
}

std::vector<std::shared_ptr<CompletionProvider>>
CompletionHandler::snapshotCompletionProviders() const {
  return registry_.snapshot();
}

bool CompletionHandler::hasCompletionProviders() const {
  return !registry_.empty();
}

}  // namespace CppMcpServer
