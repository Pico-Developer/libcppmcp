// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MRTR.h"
#include "server/Rpc/RpcBase.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace CppMcpServer {

/**
 * @brief Base class for MCP Resources.
 *
 * Resources are data sources exposed to the client, such as files,
 * databases, or any context-rich text the LLM may need to read.
 *
 * Resource metadata lives behind an opaque PIMPL (`Impl`) so the public data
 * model stays independent of the layout user subclasses compile against.
 */
class Resource : public RpcBase {
 public:
  /**
   * @brief Immutable construction parameters for a Resource.
   *
   * `uri` and `name` are required; the remaining fields are optional and
   * omitted from list responses when left at their defaults. Subclasses fill a
   * `Params` value in their constructor and pass it to the base `Resource`
   * constructor; a Resource is immutable once constructed.
   */
  struct Params : RpcBase::Param {
    /** Required globally unique Resource URI. */
    std::string uri;
    /** Optional content MIME type. */
    std::string mimeType;
    /** Optional audience, priority, and last-modified annotations. */
    CppMcp::Annotations annotations;
    /** Optional raw content size in bytes before encoding/tokenization. */
    std::optional<uint64_t> size;
  };

  /**
   * @brief Constructs an immutable Resource definition.
   * @param params Complete Resource metadata.
   */
  explicit Resource(Params params);
  /** @brief Releases Resource metadata. */
  ~Resource() override;

  /**
   * @brief Gets the unique URI for this resource.
   * @return The URI string (for example, `file:///path/to/file.txt` or
   * `database://records/42`).
   */
  const std::string &getUri() const;

  /**
   * @brief Gets the MIME type of the resource content.
   * @return A string representing the MIME type (e.g., text/plain).
   */
  const std::string &getMimeType() const;

  // Title, icons, and `_meta` getters are inherited from RpcBase
  // (getTitle/getIcons/getMetaJsonObj).

  /**
   * @brief Returns typed Resource annotations.
   * @return Immutable audience, priority, and last-modified annotations.
   */
  const CppMcp::Annotations &getAnnotations() const;

  /**
   * @brief Gets the optional resource size in bytes (MCP Resource field
   * `size`).
   * @return Size in bytes, or nullopt when unknown.
   */
  std::optional<uint64_t> getSize() const;

  /**
   * @brief Reads the resource contents for `resources/read`.
   *
   * `InputContext` carries request identity, MRTR retry state, and the client
   * capability snapshot. Return a complete `ReadResourceResult`, including its
   * required cache hints, or an `InputRequiredResult`.
   * @param ctx Per-call input context.
   * @return Completed Resource result or MRTR continuation request.
   */
  virtual std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
  read(const CppMcp::InputContext &ctx) = 0;

 protected:
  /**
   * @brief Notify subscribers that this resource's content/state changed.
   *
   * Concrete resource implementations should call this when they detect a
   * change to the resource identified by the resource URI. The owning
   * ResourcesHandler routes `notifications/resources/updated` to every
   * `subscriptions/listen` stream that subscribed to this URI.
   *
   * @return True when this resource has a URI and the update was emitted.
   */
  bool notifyUpdated() const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
