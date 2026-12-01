// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Resource.h"
#include "server/Rpc/RpcBase.h"

#include <memory>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Interface for providing dynamic resources.
 *
 * Allows resources to be generated dynamically for the current stateless
 * request owner/principal.
 *
 * Resource providers are used by `resources/list` and `resources/read` to
 * expose resources that are not known statically at server startup. Provider
 * methods may run concurrently and should scope results with `principal_key`
 * when resources differ by authenticated caller.
 */
class ResourceProvider : public RpcBase {
 public:
  /**
   * @brief Immutable construction parameters for a ResourceProvider.
   *
   * Inherits the provider's programmatic `name`, description, optional
   * rate-limit rule, and other shared metadata from `RpcBase::Param`.
   * Subclasses fill a `Params` value and pass it to the base constructor.
   */
  struct Params : RpcBase::Param {};

  /**
   * @brief Constructs an immutable dynamic Resource provider definition.
   * @param params Complete provider metadata.
   */
  explicit ResourceProvider(Params params);
  /** @brief Releases provider metadata. */
  ~ResourceProvider() override;

  /**
   * @brief Generates a list of available resources dynamically.
   * @param principal_key Owner/principal key for the current stateless request.
   * @return A vector of shared pointers to dynamically generated Resource
   * objects.
   */
  virtual std::vector<std::shared_ptr<Resource>> listResources(
      const std::string &principal_key) = 0;

  /**
   * @brief Retrieves a specific resource if this provider handles it.
   * @param principal_key Owner/principal key for the current stateless request.
   * @param uri The requested resource URI.
   * @return A valid Resource pointer if found, otherwise nullptr.
   */
  virtual std::shared_ptr<Resource> getResource(
      const std::string &principal_key, const std::string &uri) = 0;
};

}  // namespace CppMcpServer
