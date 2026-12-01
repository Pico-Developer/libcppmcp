// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "server/RateLimitTypes.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

class MCPServer;

/**
 * @brief Shared base for public MCP objects owned by method handlers.
 *
 * Tools, resources, prompts, resource templates, completion providers, and
 * resource providers bind to their owning MCPServer for protected runtime
 * helpers such as progress and notifications.
 *
 * Data members live behind an opaque PIMPL (`Impl`) so the on-the-wire data
 * model can evolve without breaking the ABI/layout seen by subclasses in user
 * code.
 */
class RpcBase {
 public:
  /**
   * @brief Fields common to registered MCP objects.
   *
   * `name` and `description` identify the object; `title`, `icons`, and `_meta`
   * are optional display metadata; `rateLimitRule` is the optional per-object
   * rate-limit policy. Each object type's `Params` inherits from this struct,
   * so shared fields are declared once and flow through a single `RpcBase`
   * constructor.
   */
  struct Param {
    /** Programmatic object name; required for named MCP surfaces. */
    std::string name;
    /** Optional human-readable description. */
    std::string description;
    /** Optional UI display title. */
    std::string title;
    /**
     * Optional MCP icon descriptor array.
     *
     * Every descriptor is validated once during construction.
     */
    std::vector<CppMcp::Icon> icons;
    /**
     * Optional application metadata emitted as `_meta`.
     *
     * Serialize one complete JSON object with any JSON library. Invalid JSON,
     * invalid metadata keys, and MCP-reserved keys are rejected during
     * construction.
     */
    std::optional<std::string> meta_jsonObj;
    /** Optional object-specific server rate-limit rule. */
    std::optional<RateLimitRule> rateLimitRule;
  };

  /**
   * @brief Constructs immutable shared metadata.
   * @param metadata Common object fields moved into the new instance.
   */
  explicit RpcBase(Param metadata);
  /** @brief Releases metadata and any handler lease held by the object. */
  virtual ~RpcBase();

  /**
   * @brief Unique programmatic name of this MCP object (tool/resource/prompt
   * name).
   * @return Immutable programmatic name.
   */
  const std::string &getName() const;
  /**
   * @brief Human-readable description of this MCP object.
   * @return Immutable description, or an empty string when unset.
   */
  const std::string &getDescription() const;

  /**
   * @brief Optional UI-friendly title (MCP `title`); empty when unset.
   * @return Immutable display title.
   */
  const std::string &getTitle() const;
  /**
   * @brief Optional validated icon descriptors (MCP `icons`).
   * @return Immutable valid icon array, empty when unset.
   */
  const std::vector<CppMcp::Icon> &getIcons() const;
  /**
   * @brief Optional validated `_meta` object carried through list responses.
   * @return Immutable application metadata, or nullopt when unset.
   */
  const std::optional<std::string> &getMetaJsonObj() const;

  /**
   * @brief Returns this object's optional rate-limit rule.
   * @return Immutable optional rule.
   */
  const std::optional<RateLimitRule> &getRateLimitRule() const;

  /**
   * @brief Binds the owning MCPServer, or unbinds when passed nullptr.
   * @param server Server that owns this object, or nullptr when unregistered.
   * @return True when the lease was acquired/released; false when another
   * server currently owns the object.
   */
  bool bindServer(MCPServer *server);

 protected:
  /**
   * @brief Emit a `notifications/progress` for the given request's progress
   * token, if valid.
   * @param context Current request input context.
   * @param progress Current progress value.
   * @param total Optional total; zero omits it.
   * @param message Optional human-readable progress message.
   * @return True when the notification was accepted.
   */
  bool sendProgress(const CppMcp::InputContext &context, double progress,
                    double total = 0.0, const std::string &message = "") const;

  /**
   * @brief Emit a JSON-RPC notification via the handler.
   * @param context Current request input context.
   * @param method JSON-RPC notification method.
   * @param params_jsonObj Notification parameters.
   * @return True when the notification was accepted.
   */
  bool sendNotification(const CppMcp::InputContext &context,
                        const std::string &method,
                        const std::string &params_jsonObj = "{}") const;

  /**
   * @brief Emits `notifications/resources/updated` for a resource URI.
   * @param uri Updated resource URI.
   * @return True when this object is bound and the notification was accepted.
   */
  bool emitResourceUpdated(const std::string &uri) const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
