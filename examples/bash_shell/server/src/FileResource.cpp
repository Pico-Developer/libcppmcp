// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "FileResource.h"

#include "server/MCPServer.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace McpShellServerExample {

static bool startsWith(const std::string &s, const char *prefix) {
  const std::string p(prefix);
  return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

static std::string toLowerAscii(std::string s) {
  for (char &c : s) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return s;
}

static std::string guessMimeTypeFromPath(const std::string &filepath) {
  fs::path p(filepath);
  std::string ext = toLowerAscii(p.extension().string());
  if (!ext.empty() && ext.front() == '.') {
    ext.erase(ext.begin());
  }

  static const std::unordered_map<std::string, std::string> kExtToMime = {
      {"txt", "text/plain"},
      {"log", "text/plain"},
      {"md", "text/markdown"},
      {"json", "application/json"},
      {"yaml", "application/x-yaml"},
      {"yml", "application/x-yaml"},
      {"xml", "application/xml"},
      {"csv", "text/csv"},
      {"html", "text/html"},
      {"htm", "text/html"},
      {"png", "image/png"},
      {"jpg", "image/jpeg"},
      {"jpeg", "image/jpeg"},
      {"gif", "image/gif"},
      {"webp", "image/webp"},
      {"pdf", "application/pdf"},
      {"bin", "application/octet-stream"},
  };

  auto it = kExtToMime.find(ext);
  if (it != kExtToMime.end()) {
    return it->second;
  }
  return "application/octet-stream";
}

static bool isTextLikeMime(const std::string &mime) {
  if (mime.empty()) {
    return true;
  }
  if (startsWith(mime, "text/")) {
    return true;
  }
  // Common structured types that are still UTF-8 text.
  return (mime == "application/json" || mime == "application/xml" ||
          mime == "application/x-yaml");
}

static std::string percentEncodePath(const std::string &s) {
  std::ostringstream out;
  out << std::uppercase << std::hex;
  for (char character : s) {
    const unsigned char c = static_cast<unsigned char>(character);
    const bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                            c == '_' || c == '~';
    if (unreserved || c == '/') {
      out << static_cast<char>(c);
    } else {
      out << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
    }
  }
  return out.str();
}

// FileResource
// ============================================================================

namespace {
// Computes the resource identity (uri/name/description) for a file in one place
// so the URI/name derivation and its fallback stay in a single try/catch.
CppMcpServer::Resource::Params makeFileParams(const std::string &filepath,
                                              const std::string &shell_id) {
  CppMcpServer::Resource::Params params;
  std::string name;
  try {
    fs::path p(filepath);
    // Provide a unique URI per shell to distinguish files in different shells'
    // directories.
    params.uri =
        "shell://" + shell_id + percentEncodePath(fs::absolute(p).string());
    name = p.filename().string() + " (" + shell_id + ")";
  } catch (const std::exception &) {
    params.uri = "shell://" + shell_id + "/" + percentEncodePath(filepath);
    name = filepath + " (" + shell_id + ")";
  }
  params.description = "File contents of " + name;
  params.name = std::move(name);
  params.mimeType = guessMimeTypeFromPath(filepath);
  return params;
}
}  // namespace

FileResource::FileResource(const std::string &filepath,
                           const std::string &shell_id)
    : CppMcpServer::Resource(makeFileParams(filepath, shell_id)),
      filepath_(filepath),
      shell_id_(shell_id) {}

// FileResource::read
// ---------------------------------------------------------------------------

std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
FileResource::read(const CppMcp::InputContext &ctx) {
  CppMcp::ReadResourceResult result;
  result.cacheScope = ctx.principal.empty() ? CppMcp::CacheScope::Public
                                            : CppMcp::CacheScope::Private;
  std::ifstream file(filepath_, std::ios::in | std::ios::binary);
  if (!file.is_open()) {
    result.contents.push_back(CppMcp::ResourceContents::makeText(
        getUri(), "Error: Cannot open or read file: " + filepath_,
        getMimeType()));
    return result;
  }

  std::uintmax_t total_bytes = 0;
  try {
    total_bytes = fs::file_size(filepath_);
  } catch (...) {
    total_bytes = 0;
  }

  const bool can_report_progress = ctx.progressToken.has_value();
  const std::string progress_msg = getName().empty()
                                       ? std::string("Reading resource")
                                       : ("Reading " + getName());
  if (can_report_progress) {
    // Only emit progress when the client supplied a progressToken in the
    // request -- basic/utilities/progress.md.
    sendProgress(ctx, 0.0, static_cast<double>(total_bytes), progress_msg);
  }

  constexpr std::size_t kChunkSize = 64 * 1024;
  std::vector<char> buf(kChunkSize);
  std::string out;
  if (total_bytes > 0 && total_bytes <= (32ULL * 1024ULL * 1024ULL)) {
    // Avoid huge upfront allocations for very large files.
    out.reserve(static_cast<std::size_t>(total_bytes));
  }

  std::uintmax_t read_bytes = 0;
  int last_percent = -1;
  while (file.good()) {
    file.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = file.gcount();
    if (n <= 0) {
      break;
    }

    out.append(buf.data(), static_cast<std::size_t>(n));
    read_bytes += static_cast<std::uintmax_t>(n);

    if (can_report_progress && total_bytes > 0) {
      const int percent =
          static_cast<int>((100.0 * static_cast<double>(read_bytes)) /
                           static_cast<double>(total_bytes));
      // Throttle notifications to avoid spamming clients.
      if (percent >= 100 || percent >= last_percent + 5) {
        last_percent = percent;
        sendProgress(ctx, static_cast<double>(read_bytes),
                     static_cast<double>(total_bytes), progress_msg);
      }
    }
  }

  if (can_report_progress) {
    sendProgress(ctx, static_cast<double>(read_bytes),
                 static_cast<double>(total_bytes), progress_msg);
  }

  if (isTextLikeMime(getMimeType())) {
    result.contents.push_back(CppMcp::ResourceContents::makeText(
        getUri(), std::move(out), getMimeType()));
    return result;
  }

  result.contents.push_back(CppMcp::ResourceContents::makeBlob(
      getUri(), CppMcp::base64Encode(out), getMimeType()));
  return result;
}

}  // namespace McpShellServerExample
