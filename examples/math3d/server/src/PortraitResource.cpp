// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "PortraitResource.h"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace Math3DServerExample {

namespace {

std::filesystem::path normalizedExecutablePath(
    const std::filesystem::path &candidate) {
  std::error_code error;
  std::filesystem::path canonical =
      std::filesystem::canonical(candidate, error);
  if (!error) {
    return canonical;
  }
  error.clear();
  const std::filesystem::path absolute =
      std::filesystem::absolute(candidate, error);
  return error ? candidate : absolute;
}

std::filesystem::path resolveExecutablePath(
    const std::filesystem::path &executable_path) {
  if (executable_path.has_parent_path()) {
    return normalizedExecutablePath(executable_path);
  }

  const char *path_value = std::getenv("PATH");
  if (path_value != nullptr) {
#ifdef _WIN32
    constexpr char kPathSeparator = ';';
#else
    constexpr char kPathSeparator = ':';
#endif
    const std::string paths(path_value);
    std::size_t start = 0;
    while (start <= paths.size()) {
      const std::size_t end = paths.find(kPathSeparator, start);
      const std::string entry = paths.substr(
          start, end == std::string::npos ? std::string::npos : end - start);
      if (!entry.empty()) {
        std::filesystem::path candidate =
            std::filesystem::path(entry) / executable_path;
#ifdef _WIN32
        if (!candidate.has_extension()) {
          candidate += ".exe";
        }
#endif
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error) && !error) {
          return normalizedExecutablePath(candidate);
        }
        error.clear();
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }

  return normalizedExecutablePath(executable_path);
}

}  // namespace

CppMcpServer::Resource::Params PortraitResource::makeParams(
    const std::filesystem::path &path) {
  CppMcpServer::Resource::Params params;
  params.uri = "math3d://assets/praveen.jpeg";
  params.name = "praveen.jpeg";
  params.title = "Sample Portrait";
  params.description =
      "Bundled JPEG resource used by the 3D math server sample.";
  params.mimeType = "image/jpeg";
  std::error_code error;
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (!error) {
    params.size = static_cast<std::uint64_t>(size);
  }
  params.annotations.audience = {CppMcp::MessageRole::User,
                                 CppMcp::MessageRole::Assistant};
  return params;
}

PortraitResource::PortraitResource(std::filesystem::path path)
    : CppMcpServer::Resource(makeParams(path)), path_(std::move(path)) {}

std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
PortraitResource::read(const CppMcp::InputContext &ctx) {
  (void)ctx;
  CppMcp::ReadResourceResult result;
  result.cacheScope = CppMcp::CacheScope::Public;
  std::ifstream input(path_, std::ios::binary);
  if (!input) {
    // ResourceHelper::textResult(...) is the concise alternative for a
    // one-text-content result. This example constructs the result directly so
    // all success and error paths share the same cache metadata.
    result.contents.push_back(CppMcp::ResourceContents::makeText(
        getUri(), "Unable to open bundled JPEG: " + path_.string(),
        "text/plain"));
    return result;
  }
  const std::string bytes((std::istreambuf_iterator<char>(input)),
                          std::istreambuf_iterator<char>());
  if (input.bad()) {
    result.contents.push_back(CppMcp::ResourceContents::makeText(
        getUri(), "Unable to read bundled JPEG: " + path_.string(),
        "text/plain"));
    return result;
  }

  // CppMcpServer::ResourceHelper::blobResult(
  //     getUri(), CppMcp::base64Encode(bytes), getMimeType(),
  //     CppMcp::CacheScope::Public)
  // builds the equivalent one-blob result and validates the Base64. Direct
  // construction is useful here because `result` already carries shared state.
  result.contents.push_back(CppMcp::ResourceContents::makeBlob(
      getUri(), CppMcp::base64Encode(bytes), getMimeType()));
  return result;
}

std::filesystem::path bundledResourceDirectory(
    const std::filesystem::path &executable_path) {
  std::error_code error;
  const std::filesystem::path absolute = resolveExecutablePath(executable_path);
  const std::filesystem::path directory =
      absolute.has_parent_path() ? absolute.parent_path()
                                 : std::filesystem::current_path(error);
  return directory / "mcpfolder";
}

}  // namespace Math3DServerExample
