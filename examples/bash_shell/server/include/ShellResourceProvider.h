// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/ResourceProvider.h"

#include "ShellManager.h"

#include <memory>
#include <string>
#include <vector>

namespace McpShellServerExample {

/**
 * @brief A dynamic resource provider that lists and reads files from the
 * current working directory of each active bash shell process owned by the
 * current principal/request owner.
 *
 * Each file is exposed as a `FileResource` with a stable URI of the form
 * `shell://<public_shell_id><absolute_path>`.
 */
class ShellResourceProvider : public CppMcpServer::ResourceProvider {
 public:
  /**
   * @brief Constructs the provider.
   * @param manager Shared ShellManager used to enumerate owner-scoped shells.
   */
  explicit ShellResourceProvider(std::shared_ptr<ShellManager> manager);

  /**
   * @brief Lists resources for the calling owner/principal.
   *
   * The provider returns a `FileResource` entry for each regular file in the
   * current working directory of each active shell owned by the principal.
   * @param principal_key Owner/principal key used to scope shell resources.
   * @return Dynamic Resource instances visible to that owner.
   * @throws Filesystem errors are ignored so one unreadable shell directory
   * does not fail the list.
   */
  std::vector<std::shared_ptr<CppMcpServer::Resource>> listResources(
      const std::string &principal_key) override;

  /**
   * @brief Resolves a resource by URI.
   *
   * This is implemented by enumerating current resources and matching on `uri`.
   * @param principal_key Owner/principal key used to scope shell resources.
   * @param uri Resource URI requested by `resources/read`.
   * @return Matching Resource instance, or nullptr when the URI is not exposed.
   * @throws Does not throw; lookup errors result in nullptr.
   */
  std::shared_ptr<CppMcpServer::Resource> getResource(
      const std::string &principal_key, const std::string &uri) override;

 private:
  static CppMcpServer::ResourceProvider::Params makeParams();
  std::shared_ptr<ShellManager> manager_;

  // Returns the current working directory of a shell process.
  std::string getShellCwd(const std::string &shell_id);
};

}  // namespace McpShellServerExample
