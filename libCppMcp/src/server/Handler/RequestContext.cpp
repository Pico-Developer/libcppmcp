// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Handler/RequestContext.h"

namespace CppMcpServer {

bool RequestContext::hasScope(const std::string &scope) const {
  for (const std::string &granted_scope : grantedScopes) {
    if (granted_scope == scope) {
      return true;
    }
  }
  return false;
}

bool RequestContext::hasExtension(const std::string &extension_id) const {
  return clientCapabilities.hasExtension(extension_id);
}

bool RequestContext::hasCapability(const char *key) const {
  return clientCapabilities.has(key);
}

bool RequestContext::clientSupportsRoots() const {
  return clientCapabilities.supportsRoots();
}

bool RequestContext::clientSupportsSampling() const {
  return clientCapabilities.supportsSampling();
}

bool RequestContext::clientSupportsSamplingTools() const {
  return clientCapabilities.supportsSamplingTools();
}

bool RequestContext::clientSupportsElicitation() const {
  return clientCapabilities.supportsElicitation();
}

bool RequestContext::clientSupportsTasks() const {
  return clientCapabilities.supportsTasks();
}

}  // namespace CppMcpServer
