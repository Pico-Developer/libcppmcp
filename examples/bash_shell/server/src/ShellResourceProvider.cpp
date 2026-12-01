// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellResourceProvider.h"

#include "BashShell.h"
#include "FileResource.h"

#include <filesystem>
#include <limits.h>
#include <stdio.h>
#include <string>
#include <unistd.h>
#include <utility>

namespace fs = std::filesystem;

namespace McpShellServerExample {

static bool startsWith(const std::string &s, const std::string &prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return 10 + (c - 'a');
  }
  if (c >= 'A' && c <= 'F') {
    return 10 + (c - 'A');
  }
  return -1;
}

static std::string percentDecodePath(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      const int hi = hexVal(s[i + 1]);
      const int lo = hexVal(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

// ShellResourceProvider
// ============================================================================

// ShellResourceProvider::ShellResourceProvider
// ---------------------------------------------------------------------------
CppMcpServer::ResourceProvider::Params ShellResourceProvider::makeParams() {
  CppMcpServer::ResourceProvider::Params params;
  params.name = "shell_files";
  params.description =
      "Provides files from the current working directory of active shells.";
  return params;
}

ShellResourceProvider::ShellResourceProvider(
    std::shared_ptr<ShellManager> manager)
    : CppMcpServer::ResourceProvider(makeParams()),
      manager_(std::move(manager)) {}

// ShellResourceProvider::getShellCwd
// ---------------------------------------------------------------------------
std::string ShellResourceProvider::getShellCwd(const std::string &shell_id) {
  auto shell = manager_->getShell(shell_id);
  if (!shell || !shell->isActive()) {
    return "";
  }

  // Determine the shell process CWD without issuing `pwd` inside the
  // interactive shell, which may be busy executing a long-running command.
  const pid_t shell_pid = shell->getPid();

  // Prefer /proc on Linux where available; fall back to lsof below on other
  // systems.
#if defined(__linux__)
  {
    const std::string link = "/proc/" + std::to_string(shell_pid) + "/cwd";
    char path_buf[PATH_MAX];
    const ssize_t n = ::readlink(link.c_str(), path_buf, sizeof(path_buf) - 1);
    if (n > 0) {
      path_buf[n] = '\0';
      return std::string(path_buf);
    }
  }
#endif

  const std::string cmd = "lsof -a -p " + std::to_string(shell_pid) +
                          " -d cwd -Fn | tail -1 | sed 's/^n//'";
  std::string result;

  FILE *pipe = popen(cmd.c_str(), "r");
  if (!pipe) {
    return "";
  }

  char buffer[1024];
  while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
    result += buffer;
  }
  pclose(pipe);

  // Trim newline.
  if (!result.empty() && result.back() == '\n') {
    result.pop_back();
  }

  return result;
}

// ShellResourceProvider::listResources
// ---------------------------------------------------------------------------
std::vector<std::shared_ptr<CppMcpServer::Resource>>
ShellResourceProvider::listResources(const std::string &principal_key) {
  // Resources are derived from active shells' current working directories
  // rather than statically declared, so resources/list is recomputed per
  // request -- server/resources.md.
  std::vector<std::shared_ptr<CppMcpServer::Resource>> dynamic_resources;

  std::vector<std::string> shell_ids;
  std::vector<bool> active_status;
  manager_->listShells(shell_ids, active_status);

  const std::string owner_prefix = principal_key + "_";

  for (size_t i = 0; i < shell_ids.size(); ++i) {
    if (active_status[i] && shell_ids[i].find(owner_prefix) == 0) {
      const std::string public_shell_id =
          shell_ids[i].substr(owner_prefix.length());
      const std::string cwd = getShellCwd(shell_ids[i]);

      if (!cwd.empty()) {
        try {
          fs::path dir(cwd);
          if (fs::exists(dir) && fs::is_directory(dir)) {
            for (const auto &entry : fs::directory_iterator(dir)) {
              if (fs::is_regular_file(entry)) {
                dynamic_resources.push_back(std::make_shared<FileResource>(
                    entry.path().string(), public_shell_id));
              }
            }
          }
        } catch (const std::exception &) {
          // Ignore access errors
        }
      }
    }
  }

  return dynamic_resources;
}

// ShellResourceProvider::getResource
// ---------------------------------------------------------------------------
std::shared_ptr<CppMcpServer::Resource> ShellResourceProvider::getResource(
    const std::string &principal_key, const std::string &uri) {
  // Fast-path: parse `shell://<shellId><absolute_path>` URIs (same shape as
  // FileResource and ShellResourceTemplate). Note: shellId here is the public
  // shell id (e.g. shell_1), not the internal owner-prefixed id.
  static const std::string kPrefix = "shell://";
  if (startsWith(uri, kPrefix)) {
    const std::string rest = uri.substr(kPrefix.size());
    const size_t slash_pos = rest.find('/');
    if (slash_pos != std::string::npos && slash_pos > 0) {
      const std::string public_shell_id = rest.substr(0, slash_pos);
      const std::string encoded_path =
          rest.substr(slash_pos);  // includes leading '/'

      // Validate that the shell belongs to this owner/principal.
      const std::string internal_shell_id =
          principal_key + "_" + public_shell_id;
      auto shell = manager_->getShell(internal_shell_id);
      if (shell && shell->isActive()) {
        std::string decoded_path = percentDecodePath(encoded_path);

        // Keep behavior consistent with listResources: only allow regular files
        // in the shell's current working directory.
        const std::string cwd = getShellCwd(internal_shell_id);
        if (!cwd.empty()) {
          try {
            const fs::path p(decoded_path);
            const fs::path abs = fs::absolute(p);
            const fs::path dir = abs.parent_path();
            if (dir == fs::path(cwd) && fs::exists(abs) &&
                fs::is_regular_file(abs)) {
              return std::make_shared<FileResource>(abs.string(),
                                                    public_shell_id);
            }
          } catch (...) {
            // Fall through to snapshot scan below.
          }
        }
      }
    }
  }

  // Fallback: enumerate the list and match by exact URI.
  auto resources = listResources(principal_key);
  for (const auto &res : resources) {
    if (res && res->getUri() == uri) {
      return res;
    }
  }
  return nullptr;
}

}  // namespace McpShellServerExample
