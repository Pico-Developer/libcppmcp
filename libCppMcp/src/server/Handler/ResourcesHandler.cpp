// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/ResourcesHandler.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceProvider.h"
#include "server/Rpc/ResourceTemplate.h"

#include <algorithm>

namespace CppMcpServer {

void ResourcesHandler::setResourceObjectRules(const std::string &uri,
                                              const RateLimitRule &rule) {
  MCPServer &server = getServer();
  server.rateLimiter().setObjectRule(
      CppMcp::toString(CppMcp::MethodNames::ResourcesRead), uri, rule);
}

void ResourcesHandler::removeResourceObjectRules(const std::string &uri) {
  MCPServer &server = getServer();
  server.rateLimiter().removeObjectRule(
      CppMcp::toString(CppMcp::MethodNames::ResourcesRead), uri);
}

void ResourcesHandler::broadcastListChanged() {
  WireMethodHandler::broadcastListChanged(
      CppMcp::kCapabilityResources,
      CppMcp::MethodNames::NotificationsResourcesListChanged);
}

// Builds the `resources/list` entry for a single resource. Shared by the
// static and provider-backed passes so both emit identical optional metadata
// (title, icons, annotations, `_meta`, size). The caller filters invalid URIs.
static jsoncons::json buildResourceListEntry(const Resource &r) {
  jsoncons::json resJson(jsoncons::json_object_arg);
  resJson["uri"] = r.getUri();
  resJson["name"] = r.getName();
  resJson["description"] = r.getDescription();
  resJson["mimeType"] = r.getMimeType();
  CppMcpServer::appendCommonMetadata(resJson, r);
  const jsoncons::json annotations =
      CppMcpServer::annotationsToJson(r.getAnnotations());
  if (!annotations.empty()) {
    resJson["annotations"] = annotations;
  }
  const std::optional<uint64_t> size = r.getSize();
  if (size.has_value()) {
    resJson["size"] = *size;
  }
  return resJson;
}

// ResourcesHandler: Lifecycle
// ============================================================================

ResourcesHandler::ResourcesHandler()
    : WireMethodHandler(
          {CppMcp::toString(CppMcp::MethodNames::ResourcesList),
           CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList),
           CppMcp::toString(CppMcp::MethodNames::ResourcesRead)}),
      resources_(this),
      resource_providers_(this),
      resource_templates_(this) {}

ResourcesHandler::~ResourcesHandler() = default;

bool ResourcesHandler::handle(const WireRequestContext &ctx,
                              const jsoncons::json &request,
                              jsoncons::json &response,
                              jsoncons::json &result) {
  if (ctx.method == CppMcp::toString(CppMcp::MethodNames::ResourcesList)) {
    return handleResourcesList(ctx, request, response, result);
  }
  if (ctx.method ==
      CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList)) {
    return handleResourcesTemplatesList(ctx, request, response, result);
  }
  return handleResourcesRead(ctx, request, response, result);
}

// ResourcesHandler: JSON-RPC dispatch
// ============================================================================

bool ResourcesHandler::handleResourcesList(const WireRequestContext &ctx,
                                           const jsoncons::json &request,
                                           jsoncons::json &response,
                                           jsoncons::json &result) {
  const jsoncons::json params = McpWireProtocol::optionalObjectParams(
      request, response, CppMcp::toString(CppMcp::MethodNames::ResourcesList));
  if (params.is_null()) {
    return true;  // Optional pagination params must be an object before cursor
  }
  // parsing.

  // resources/list uses opaque cursor pagination (position token, not a page
  // number); an invalid cursor is rejected as -32602. See
  // server/utilities/pagination.md.
  int startIndex = 0;
  int limit = 0;
  if (!McpWireProtocol::decodePageWindow(params, response, startIndex, limit)) {
    return true;
  }

  std::vector<std::shared_ptr<Resource>> static_resources;
  std::vector<std::shared_ptr<ResourceProvider>> providers;
  snapshotResources(static_resources, providers);

  std::vector<jsoncons::json> allResources;
  for (const auto &r : static_resources) {
    if (!r || r->getName().empty() || !CppMcp::isValidUri(r->getUri())) {
      continue;
    }
    allResources.push_back(buildResourceListEntry(*r));
  }
  for (const auto &provider : providers) {
    auto dynamicResources = provider->listResources(ctx.principal);
    for (const auto &r : dynamicResources) {
      if (!r || r->getName().empty() || !CppMcp::isValidUri(r->getUri())) {
        continue;
      }
      allResources.push_back(buildResourceListEntry(*r));
    }
  }

  jsoncons::json resourcesArray(jsoncons::json_array_arg);
  for (size_t i = static_cast<size_t>(startIndex);
       i < allResources.size() && i < static_cast<size_t>(startIndex + limit);
       ++i) {
    resourcesArray.push_back(allResources[i]);
  }
  result["resources"] = resourcesArray;
  McpWireProtocol::emitNextCursor(result, startIndex, limit,
                                  static_cast<int>(allResources.size()));
  // Provider-backed and authenticated listings may be principal-specific.
  McpWireProtocol::applyCacheHints(
      result, /*ttl_ms=*/0,
      (providers.empty() && ctx.principal.empty()) ? "public" : "private");
  return true;
}

bool ResourcesHandler::handleResourcesTemplatesList(
    const WireRequestContext &ctx, const jsoncons::json &request,
    jsoncons::json &response, jsoncons::json &result) {
  const jsoncons::json params = McpWireProtocol::optionalObjectParams(
      request, response,
      CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList));
  if (params.is_null()) {
    return true;  // Optional pagination params must be an object before cursor
  }
  // parsing.

  // resources/templates/list is paginated with the same opaque cursor model as
  // the other list operations. See server/utilities/pagination.md.
  int startIndex = 0;
  int limit = 0;
  if (!McpWireProtocol::decodePageWindow(params, response, startIndex, limit)) {
    return true;
  }

  std::vector<std::shared_ptr<ResourceTemplate>> templates;
  snapshotResourceTemplates(templates);

  jsoncons::json templatesArray(jsoncons::json_array_arg);
  const size_t start = static_cast<size_t>(startIndex);
  const size_t end =
      std::min(templates.size(), static_cast<size_t>(startIndex + limit));
  for (size_t i = start; i < end; ++i) {
    const auto &t = templates[i];
    if (!t) {
      continue;
    }

    jsoncons::json tJson(jsoncons::json_object_arg);
    tJson["uriTemplate"] = t->getUriTemplate();
    tJson["name"] = t->getName();
    tJson["description"] = t->getDescription();
    tJson["mimeType"] = t->getMimeType();
    CppMcpServer::appendCommonMetadata(tJson, *t);
    const jsoncons::json annotations =
        CppMcpServer::annotationsToJson(t->getAnnotations());
    if (!annotations.empty()) {
      tJson["annotations"] = annotations;
    }

    templatesArray.push_back(tJson);
  }

  result["resourceTemplates"] = templatesArray;
  McpWireProtocol::emitNextCursor(result, startIndex, limit,
                                  static_cast<int>(templates.size()));
  McpWireProtocol::applyCacheHints(
      result, /*ttl_ms=*/0, ctx.principal.empty() ? "public" : "private");
  return true;
}

bool ResourcesHandler::handleResourcesRead(const WireRequestContext &ctx_req,
                                           const jsoncons::json &request,
                                           jsoncons::json &response,
                                           jsoncons::json &result) {
  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(
          request, params, response,
          CppMcp::toString(CppMcp::MethodNames::ResourcesRead)) ||
      !McpWireProtocol::requireStringParam(
          params, "uri", response,
          CppMcp::toString(CppMcp::MethodNames::ResourcesRead))) {
    return true;  // Validate required URI before resolving resources so schema
                  // errors do not become not-found.
  }
  std::string uri = params["uri"].as<std::string>();
  if (!CppMcp::isValidUri(uri)) {
    McpWireProtocol::setInvalidParams(
        response, "Invalid params: resources/read requires a valid URI");
    return true;
  }
  bool dynamic_resource = false;
  std::shared_ptr<Resource> targetResource =
      resolveResource(ctx_req.principal, uri, dynamic_resource);

  if (targetResource) {
    struct HandlerBinding {
      HandlerBinding(const std::shared_ptr<Resource> &resource,
                     MCPServer *server)
          : resource_(resource) {
        bound_ = resource_->bindServer(server);
      }
      ~HandlerBinding() {
        if (bound_) {
          (void)resource_->bindServer(nullptr);
        }
      }

      std::shared_ptr<Resource> resource_;
      bool bound_ = false;
    };
    std::optional<HandlerBinding> binding;
    if (dynamic_resource) {
      binding.emplace(targetResource, &server());
      if (!binding->bound_) {
        McpWireProtocol::setError(
            response, CppMcp::JsonRpcErrorCode::InternalError,
            "Dynamic resource is already bound to another server");
        return true;
      }
    }

    // MRTR retry inputs (mrtr.md). Both optional; validate shape, else -32602.
    std::map<std::string, jsoncons::json> input_responses;
    std::optional<std::string> request_state;
    if (!McpWireProtocol::parseMrtrRetryInputs(
            params, response, input_responses, request_state)) {
      return true;
    }
    CppMcp::InputContext ctx = McpWireProtocol::makeInputContext(
        ctx_req, input_responses, std::move(request_state));

    const auto resource_result = targetResource->read(ctx);
    if (std::holds_alternative<CppMcp::InputRequiredResult>(resource_result)) {
      (void)McpWireProtocol::writeInputRequiredResult(
          std::get<CppMcp::InputRequiredResult>(resource_result), ctx, response,
          result);
      return true;
    }

    const std::optional<jsoncons::json> converted =
        CppMcp::readResourceResultToJson(
            std::get<CppMcp::ReadResourceResult>(resource_result));
    if (!converted.has_value()) {
      McpWireProtocol::setError(
          response, CppMcp::JsonRpcErrorCode::InternalError,
          "Resource returned an invalid ReadResourceResult");
      result = jsoncons::json::object();
    } else {
      result = *converted;
    }
  } else {
    // A missing resource is -32602 (Invalid params). See server/resources.md
    // (Error Handling).
    McpWireProtocol::setInvalidParams(response, "Resource not found: " + uri);
  }
  return true;
}

std::shared_ptr<Resource> ResourcesHandler::resolveResource(
    const std::string &principal, const std::string &uri,
    bool &dynamic_resource) {
  // Central resource lookup keeps resources/read validation consistent.
  dynamic_resource = false;
  if (uri.empty()) {
    return nullptr;
  }

  std::vector<std::shared_ptr<Resource>> static_resources;
  std::vector<std::shared_ptr<ResourceProvider>> providers;
  snapshotResources(static_resources, providers);

  for (const auto &r : static_resources) {
    if (r && r->getUri() == uri) {
      return r;
    }
  }

  for (const auto &provider : providers) {
    if (!provider) {
      continue;
    }
    auto target = provider->getResource(principal, uri);
    if (target) {
      dynamic_resource = true;
      return target;
    }
  }
  return nullptr;
}

// ResourcesHandler: Registry APIs
// ============================================================================

bool ResourcesHandler::registerResource(std::shared_ptr<Resource> resource) {
  if (!resource || resource->getName().empty() ||
      !CppMcp::isValidUri(resource->getUri())) {
    return false;
  }

  const std::string uri = resource->getUri();
  std::shared_ptr<Resource> registered = resources_.addIfAbsent(
      std::move(resource),
      [&uri](const Resource &existing) { return existing.getUri() == uri; });
  if (!registered) {
    return false;
  }
  if (registered->getRateLimitRule().has_value()) {
    setResourceObjectRules(registered->getUri(),
                           *registered->getRateLimitRule());
  }

  broadcastListChanged();
  return true;
}

bool ResourcesHandler::registerResourceProvider(
    std::shared_ptr<ResourceProvider> provider) {
  if (!provider || provider->getName().empty()) {
    return false;
  }
  const std::string name = provider->getName();
  if (!resource_providers_.addIfAbsent(
          std::move(provider), [&name](const ResourceProvider &existing) {
            return existing.getName() == name;
          })) {
    return false;
  }
  broadcastListChanged();
  return true;
}

bool ResourcesHandler::registerResourceTemplate(
    std::shared_ptr<ResourceTemplate> resourceTemplate) {
  if (!resourceTemplate || resourceTemplate->getName().empty()) {
    return false;
  }
  if (!CppMcp::isValidUriTemplate(resourceTemplate->getUriTemplate())) {
    return false;
  }

  const std::string uri_template = resourceTemplate->getUriTemplate();
  if (!resource_templates_.addIfAbsent(
          std::move(resourceTemplate),
          [&uri_template](const ResourceTemplate &existing) {
            return existing.getUriTemplate() == uri_template;
          })) {
    return false;
  }
  broadcastListChanged();
  return true;
}

bool ResourcesHandler::unregisterResource(
    const std::shared_ptr<Resource> &resource) {
  return onResourceRemoved(resources_.removeByInstance(resource));
}

bool ResourcesHandler::onResourceRemoved(
    const std::shared_ptr<Resource> &removed) {
  if (!removed) {
    return false;
  }
  removeResourceObjectRules(removed->getUri());
  broadcastListChanged();
  return true;
}

bool ResourcesHandler::unregisterResourceProvider(
    const std::shared_ptr<ResourceProvider> &provider) {
  if (!resource_providers_.removeByInstance(provider)) {
    return false;
  }
  broadcastListChanged();
  return true;
}

bool ResourcesHandler::unregisterResourceTemplate(
    const std::shared_ptr<ResourceTemplate> &resourceTemplate) {
  if (!resource_templates_.removeByInstance(resourceTemplate)) {
    return false;
  }
  broadcastListChanged();
  return true;
}

void ResourcesHandler::snapshotResources(
    std::vector<std::shared_ptr<Resource>> &static_resources,
    std::vector<std::shared_ptr<ResourceProvider>> &providers) const {
  static_resources = resources_.snapshot();
  providers = resource_providers_.snapshot();
}

void ResourcesHandler::snapshotResourceTemplates(
    std::vector<std::shared_ptr<ResourceTemplate>> &templates) const {
  templates = resource_templates_.snapshot();
}

bool ResourcesHandler::hasResources() const {
  return !resources_.empty() || !resource_providers_.empty();
}

bool ResourcesHandler::hasResourceTemplates() const {
  return !resource_templates_.empty();
}

// ResourcesHandler: Subscriptions
// ============================================================================

void ResourcesHandler::notifyResourceUpdated(const std::string &uri) {
  // Subscriptions live on the SubscriptionsHandler (subscriptions/listen);
  // route the update to every stream that subscribed to this URI.
  getServer().notifyResourceUpdated(uri);
}

}  // namespace CppMcpServer
