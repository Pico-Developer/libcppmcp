// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Resource.h"

#include <filesystem>

namespace Math3DServerExample {

/**
 * @brief Bundled JPEG resource exposed by the 3D math sample server.
 */
class PortraitResource final : public CppMcpServer::Resource {
 public:
  /**
   * @brief Constructs the resource from a bundled JPEG path.
   * @param path Path to `praveen.jpeg`.
   */
  explicit PortraitResource(std::filesystem::path path);

  /**
   * @brief Reads and base64-encodes the JPEG.
   * @param ctx Per-read request metadata.
   * @return `{ "blob": "<base64>" }` or an error text value.
   */
  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override;

 private:
  static CppMcpServer::Resource::Params makeParams(
      const std::filesystem::path &path);

  std::filesystem::path path_;
};

/**
 * @brief Resolves the bundled resource directory beside the executable.
 * @param executable_path `argv[0]` from the sample process.
 * @return Absolute or best-effort `mcpfolder` path.
 */
std::filesystem::path bundledResourceDirectory(
    const std::filesystem::path &executable_path);

}  // namespace Math3DServerExample
