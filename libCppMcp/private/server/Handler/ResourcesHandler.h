// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/server/Handler/Registry.h"
#include "private/server/Handler/WireMethodHandler.h"

#include <memory>
#include <string>
#include <vector>

namespace CppMcpServer {

class Resource;
class ResourceProvider;
class ResourceTemplate;

/**
 * @brief Handler for MCP resource methods.
 *
 * Implements:
 * - `resources/list`
 * - `resources/templates/list`
 * - `resources/read`
 *
 * Clients subscribe to `notifications/resources/updated` through
 * `subscriptions/listen`. This handler is private, so its registries are stored
 * directly rather than behind another implementation object.
 */
class ResourcesHandler final : public WireMethodHandler {
 public:
  /**
   * @brief Registers MCP Resource, Resource Template, and subscription
   * callbacks.
   * @throws std::bad_alloc if internal registries cannot be allocated.
   */
  ResourcesHandler();

  /**
   * @brief Releases resource registries and provider references.
   */
  ~ResourcesHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

  /**
   * @brief Registers a concrete MCP Resource exposed by `resources/list` and
   * `resources/read`.
   * @param resource Concrete Resource instance.
   * @throws std::bad_alloc if updating the registry fails.
   */
  bool registerResource(std::shared_ptr<Resource> resource);

  /**
   * @brief Registers a dynamic MCP Resource provider for
   * request/principal-owned Resources.
   * @param provider Provider invoked during `resources/list` and URI
   * resolution.
   * @throws std::bad_alloc if updating the registry fails.
   */
  bool registerResourceProvider(std::shared_ptr<ResourceProvider> provider);

  /**
   * @brief Registers an MCP Resource Template exposed by
   * `resources/templates/list`.
   * @param resourceTemplate Template metadata and URI expander.
   * @throws std::bad_alloc if updating the registry fails.
   */
  bool registerResourceTemplate(
      std::shared_ptr<ResourceTemplate> resourceTemplate);

  /** @brief Removes a concrete Resource instance. @param resource Resource
   * pointer. @return True if removed. */
  bool unregisterResource(const std::shared_ptr<Resource> &resource);
  /** @brief Removes a dynamic Resource provider instance. @param provider
   * Provider pointer. @return True if removed. */
  bool unregisterResourceProvider(
      const std::shared_ptr<ResourceProvider> &provider);

  /** @brief Removes a Resource Template instance. @param resourceTemplate
   * Template pointer. @return True if removed. */
  bool unregisterResourceTemplate(
      const std::shared_ptr<ResourceTemplate> &resourceTemplate);

  /**
   * @brief Copies current Resource registries for lock-free list/read dispatch.
   * @param static_resources Output vector for concrete Resources.
   * @param providers Output vector for dynamic Resource providers.
   */
  void snapshotResources(
      std::vector<std::shared_ptr<Resource>> &static_resources,
      std::vector<std::shared_ptr<ResourceProvider>> &providers) const;

  /**
   * @brief Copies current Resource Templates for lock-free
   * `resources/templates/list` dispatch.
   * @param templates Output vector populated with registered templates.
   */
  void snapshotResourceTemplates(
      std::vector<std::shared_ptr<ResourceTemplate>> &templates) const;

  /** @brief Reports whether the server should advertise the MCP `resources`
   * capability. @return True when any concrete/provider resource exists. */
  bool hasResources() const;
  /** @brief Reports whether Resource Templates exist. @return True when
   * `resources/templates/list` has entries. */
  bool hasResourceTemplates() const;

  /**
   * @brief Emits `notifications/resources/updated` to subscribers of a URI.
   *
   * Subscribers are tracked by `subscriptions/listen`; the notification is
   * routed to each matching subscription stream.
   * @param uri Updated Resource URI.
   */
  void notifyResourceUpdated(const std::string &uri);

 private:
  void setResourceObjectRules(const std::string &uri,
                              const RateLimitRule &rule);
  void removeResourceObjectRules(const std::string &uri);
  void broadcastListChanged();
  bool handleResourcesList(const WireRequestContext &ctx,
                           const jsoncons::json &request,
                           jsoncons::json &response, jsoncons::json &result);
  bool handleResourcesTemplatesList(const WireRequestContext &ctx,
                                    const jsoncons::json &request,
                                    jsoncons::json &response,
                                    jsoncons::json &result);
  bool handleResourcesRead(const WireRequestContext &ctx,
                           const jsoncons::json &request,
                           jsoncons::json &response, jsoncons::json &result);
  std::shared_ptr<Resource> resolveResource(const std::string &principal,
                                            const std::string &uri,
                                            bool &dynamic_resource);
  bool onResourceRemoved(const std::shared_ptr<Resource> &removed);

  Registry<Resource> resources_;
  Registry<ResourceProvider> resource_providers_;
  Registry<ResourceTemplate> resource_templates_;
};

}  // namespace CppMcpServer
