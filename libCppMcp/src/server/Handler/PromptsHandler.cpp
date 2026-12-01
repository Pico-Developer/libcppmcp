// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/PromptsHandler.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/Prompt.h"

#include <mutex>
#include <set>

namespace CppMcpServer {

// prompts/get arguments are validated against the prompt's declared arguments
// (missing required / unknown / wrong type) before invoking provider code --
// server/prompts.md
// ("Servers SHOULD validate prompt arguments before processing"; -32602 for
// missing/invalid args).
static bool validatePromptArguments(const Prompt &prompt,
                                    const jsoncons::json &arguments,
                                    jsoncons::json &response) {
  std::set<std::string> allowed;
  for (const auto &arg : prompt.getArguments()) {
    if (arg.name.empty()) {
      continue;
    }
    allowed.insert(arg.name);
    if (arg.required && !arguments.contains(arg.name)) {
      McpWireProtocol::setInvalidParams(
          response, "Invalid params: missing required prompt argument '" +
                        arg.name + "'");
      return false;
    }
  }
  for (const auto &member : arguments.object_range()) {
    const std::string &arg_key(member.key());
    if (allowed.find(arg_key) == allowed.end()) {
      McpWireProtocol::setInvalidParams(
          response,
          "Invalid params: unknown prompt argument '" + arg_key + "'");
      return false;
    }
    if (!member.value().is_string()) {
      McpWireProtocol::setInvalidParams(
          response,
          "Invalid params: prompt argument '" + arg_key + "' must be a string");
      return false;
    }
  }
  return true;
}

// PromptsHandler: Lifecycle
// ============================================================================

PromptsHandler::PromptsHandler()
    : WireMethodHandler({CppMcp::toString(CppMcp::MethodNames::PromptsList),
                         CppMcp::toString(CppMcp::MethodNames::PromptsGet)}),
      registry_(this) {}

PromptsHandler::~PromptsHandler() = default;

bool PromptsHandler::handle(const WireRequestContext &ctx,
                            const jsoncons::json &request,
                            jsoncons::json &response, jsoncons::json &result) {
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::PromptsList)) {
    return handlePromptsList(ctx, request, response, result);
  }
  return handlePromptsGet(ctx, request, response, result);
}

// PromptsHandler: JSON-RPC dispatch
// ============================================================================

bool PromptsHandler::handlePromptsList(const WireRequestContext &ctx,
                                       const jsoncons::json &request,
                                       jsoncons::json &response,
                                       jsoncons::json &result) {
  const jsoncons::json params = McpWireProtocol::optionalObjectParams(
      request, response, CppMcp::toString(CppMcp::MethodNames::PromptsList));
  if (params.is_null()) {
    return true;  // Optional list params must still be object-shaped for MCP
  }
  // cursor validation.

  // prompts/list supports cursor-based pagination -- server/prompts.md (Listing
  // Prompts).
  int startIndex = 0;
  int limit = 0;
  if (!McpWireProtocol::decodePageWindow(params, response, startIndex, limit)) {
    return true;
  }

  std::vector<std::shared_ptr<Prompt>> prompts_snapshot = snapshotPrompts();

  jsoncons::json promptsArray(jsoncons::json_array_arg);
  int i = 0;
  for (const auto &p : prompts_snapshot) {
    if (i >= startIndex && i < startIndex + limit) {
      jsoncons::json pJson;
      pJson["name"] = p->getName();
      pJson["description"] = p->getDescription();
      CppMcpServer::appendCommonMetadata(pJson,
                                         *p);  // Prompts carry no annotations.
      jsoncons::json argsArray(jsoncons::json_array_arg);
      for (const auto &arg : p->getArguments()) {
        jsoncons::json argJson;
        argJson["name"] = arg.name;
        if (!arg.title.empty()) {
          argJson["title"] = arg.title;
        }
        argJson["description"] = arg.description;
        argJson["required"] = arg.required;
        argsArray.push_back(argJson);
      }
      if (!argsArray.empty()) {
        pJson["arguments"] = argsArray;
      }
      promptsArray.push_back(pJson);
    }
    i++;
  }

  result["prompts"] = promptsArray;
  McpWireProtocol::emitNextCursor(result, startIndex, limit, i);
  McpWireProtocol::applyCacheHints(
      result, /*ttl_ms=*/0, ctx.principal.empty() ? "public" : "private");
  return true;
}

bool PromptsHandler::handlePromptsGet(const WireRequestContext &ctx_req,
                                      const jsoncons::json &request,
                                      jsoncons::json &response,
                                      jsoncons::json &result) {
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::PromptsGet)) ||
      !McpWireProtocol::requireStringParam(
          params, "name", response,
          CppMcp::toString(CppMcp::MethodNames::PromptsGet))) {
    return true;  // Validate prompt name before registry lookup so malformed
                  // params are not reported as missing prompts.
  }
  std::string name = params["name"].as<std::string>();
  if (params.contains("arguments") &&
      !CppMcpServer::isStringMap(params["arguments"])) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: prompts/get arguments must map names to strings");
    return true;
  }
  const jsoncons::json arguments_json = params.contains("arguments")
                                            ? params["arguments"]
                                            : jsoncons::json::object();
  std::map<std::string, std::string> arguments;
  for (const auto &member : arguments_json.object_range()) {
    arguments.emplace(std::string(member.key()),
                      member.value().as<std::string>());
  }

  // MRTR retry inputs (mrtr.md). Both optional; validate shape, else -32602.
  std::map<std::string, jsoncons::json> input_responses;
  std::optional<std::string> request_state;
  if (!McpWireProtocol::parseMrtrRetryInputs(params, response, input_responses,
                                             request_state)) {
    return true;
  }
  CppMcp::InputContext ctx = McpWireProtocol::makeInputContext(
      ctx_req, input_responses, std::move(request_state));

  const std::shared_ptr<Prompt> prompt =
      registry_.findIf([&](const Prompt &p) { return p.getName() == name; });
  if (!prompt) {
    McpWireProtocol::setInvalidParams(response, "Prompt not found: " + name);
    return true;
  }
  if (!validatePromptArguments(*prompt, arguments_json, response)) {
    return true;
  }
  const auto prompt_result = prompt->get(ctx, arguments);
  if (std::holds_alternative<CppMcp::InputRequiredResult>(prompt_result)) {
    (void)McpWireProtocol::writeInputRequiredResult(
        std::get<CppMcp::InputRequiredResult>(prompt_result), ctx, response,
        result);
    return true;
  }
  const std::optional<jsoncons::json> converted = CppMcp::getPromptResultToJson(
      std::get<CppMcp::GetPromptResult>(prompt_result));
  if (!converted.has_value()) {
    McpWireProtocol::setError(response, CppMcp::JsonRpcErrorCode::InternalError,
                              "Prompt returned an invalid GetPromptResult");
    result = jsoncons::json::object();
  } else {
    result = *converted;
  }
  return true;
}

// PromptsHandler: Registry APIs
// ============================================================================

bool PromptsHandler::registerPrompt(std::shared_ptr<Prompt> prompt) {
  if (!prompt || prompt->getName().empty()) {
    return false;
  }
  const std::string name = prompt->getName();
  std::shared_ptr<Prompt> registered = registry_.addIfAbsent(
      std::move(prompt),
      [&name](const Prompt &existing) { return existing.getName() == name; });
  if (!registered) {
    return false;
  }
  if (registered->getRateLimitRule().has_value()) {
    getServer().rateLimiter().setObjectRule(
        CppMcp::toString(CppMcp::MethodNames::PromptsGet),
        registered->getName(), *registered->getRateLimitRule());
  }
  // Registry mutation emits notifications/prompts/list_changed --
  // server/prompts.md (List Changed Notification).
  broadcastListChanged();
  return true;
}

bool PromptsHandler::unregisterPrompt(const std::shared_ptr<Prompt> &prompt) {
  return onPromptRemoved(registry_.removeByInstance(prompt));
}

bool PromptsHandler::onPromptRemoved(const std::shared_ptr<Prompt> &removed) {
  if (!removed) {
    return false;
  }
  getServer().rateLimiter().removeObjectRule(
      CppMcp::toString(CppMcp::MethodNames::PromptsGet), removed->getName());
  broadcastListChanged();
  return true;
}

std::vector<std::shared_ptr<Prompt>> PromptsHandler::snapshotPrompts() const {
  return registry_.snapshot();
}

bool PromptsHandler::hasPrompts() const { return !registry_.empty(); }

void PromptsHandler::broadcastListChanged() {
  WireMethodHandler::broadcastListChanged(
      CppMcp::kCapabilityPrompts,
      CppMcp::MethodNames::NotificationsPromptsListChanged);
}

}  // namespace CppMcpServer
