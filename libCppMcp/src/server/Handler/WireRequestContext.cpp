// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/WireRequestContext.h"

namespace CppMcpServer {

bool WireRequestContext::hasScope(const std::string &scope) const {
  for (const std::string &granted_scope : granted_scopes) {
    if (granted_scope == scope) {
      return true;
    }
  }
  return false;
}

bool WireRequestContext::hasExtension(const std::string &extension_id) const {
  return client_capabilities.hasExtension(extension_id);
}

bool WireRequestContext::hasCapability(const char *key) const {
  return client_capabilities.has(key);
}

bool WireRequestContext::clientSupportsRoots() const {
  return client_capabilities.supportsRoots();
}

bool WireRequestContext::clientSupportsSampling() const {
  return client_capabilities.supportsSampling();
}

bool WireRequestContext::clientSupportsSamplingTools() const {
  return client_capabilities.supportsSamplingTools();
}

bool WireRequestContext::clientSupportsElicitation() const {
  return client_capabilities.supportsElicitation();
}

bool WireRequestContext::clientSupportsTasks() const {
  return client_capabilities.supportsTasks();
}

}  // namespace CppMcpServer
