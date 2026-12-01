// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "server/Rpc/RpcBase.h"

#include <memory>
#include <optional>
#include <string>

namespace CppMcpServer {

/**
 * @brief Base class for MCP Resource Templates.
 *
 * A resource template describes how a client can construct a concrete resource
 * URI (for example, a templated URI like `file://{path}` or
 * `database://records/{recordId}`).
 *
 * This is a metadata surface; the template itself is not directly readable.
 * Clients expand the advertised RFC 6570 template and then call
 * `resources/read` with the concrete URI. The server does not expand templates
 * during request handling.
 *
 * Template metadata lives behind an opaque PIMPL (`Impl`) so the public data
 * model stays independent of the layout user subclasses compile against.
 */
class ResourceTemplate : public RpcBase {
 public:
  /**
   * @brief Immutable construction parameters for a ResourceTemplate.
   *
   * `uriTemplate` and `name` are required; the remaining fields are optional
   * and omitted from list responses when left at their defaults. Subclasses
   * fill a `Params` value in their constructor and pass it to the base
   * `ResourceTemplate` constructor; a template is immutable once constructed.
   */
  struct Params : RpcBase::Param {
    /** Required RFC 6570 URI-template string. */
    std::string uriTemplate;
    /** Optional MIME type shared by produced Resources. */
    std::string mimeType;
    /** Optional audience, priority, and last-modified annotations. */
    CppMcp::Annotations annotations;
  };

  /**
   * @brief Constructs an immutable Resource Template definition.
   * @param params Complete template metadata.
   */
  explicit ResourceTemplate(Params params);
  /** @brief Releases Resource Template metadata. */
  ~ResourceTemplate() override;

  /**
   * @brief Gets the RFC 6570 URI template string (MCP `uriTemplate`).
   * @return Immutable URI-template string.
   */
  const std::string &getUriTemplate() const;

  /**
   * @brief Gets the optional MIME type for resources produced by this template.
   * @return Immutable MIME type, or an empty string when unset.
   */
  const std::string &getMimeType() const;

  // Title, icons, and `_meta` getters are inherited from RpcBase
  // (getTitle/getIcons/getMetaJsonObj).

  /**
   * @brief Returns typed template annotations.
   * @return Immutable audience, priority, and last-modified annotations.
   */
  const CppMcp::Annotations &getAnnotations() const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
