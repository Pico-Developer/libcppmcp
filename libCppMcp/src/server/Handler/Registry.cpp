// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/Registry.h"

#include "private/server/Handler/WireMethodHandler.h"
#include "private/server/Rpc/ToolDefinition.h"

#include "server/MCPServer.h"
#include "server/Rpc/CompletionProvider.h"
#include "server/Rpc/Prompt.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceProvider.h"
#include "server/Rpc/ResourceTemplate.h"
#include "server/Rpc/Tool.h"

#include <utility>

namespace CppMcpServer {

template <typename T>
Registry<T>::Registry(WireMethodHandler *owner) : owner_(owner) {}

template <typename T>
Registry<T>::~Registry() {
  std::vector<std::shared_ptr<T>> items;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    items.swap(items_);
  }
  for (const auto &item : items) {
    if (item) {
      (void)item->bindServer(nullptr);
    }
  }
}

template <typename T>
std::shared_ptr<T> Registry<T>::addIfAbsent(
    std::shared_ptr<T> object, const std::function<bool(const T &)> &conflict) {
  if (!object) {
    return nullptr;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto &existing : items_) {
      if (existing && conflict(*existing)) {
        return nullptr;
      }
    }
    if (!object->bindServer(&owner_->server())) {
      return nullptr;
    }
    items_.push_back(object);
  }
  return object;
}

template <typename T>
std::shared_ptr<T> Registry<T>::removeByInstance(
    const std::shared_ptr<T> &instance) {
  if (!instance) {
    return nullptr;
  }
  return removeIf(
      [&instance](const std::shared_ptr<T> &item) { return item == instance; });
}

template <typename T>
std::vector<std::shared_ptr<T>> Registry<T>::snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return items_;
}

template <typename T>
std::shared_ptr<T> Registry<T>::findIf(
    const std::function<bool(const T &)> &predicate) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto &item : items_) {
    if (item && predicate(*item)) {
      return item;
    }
  }
  return nullptr;
}

template <typename T>
bool Registry<T>::empty() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return items_.empty();
}

template <typename T>
std::shared_ptr<T> Registry<T>::removeIf(
    const std::function<bool(const std::shared_ptr<T> &)> &predicate) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = items_.begin(); it != items_.end(); ++it) {
    if (!predicate(*it)) {
      continue;
    }
    std::shared_ptr<T> removed = *it;
    items_.erase(it);
    if (removed) {
      (void)removed->bindServer(nullptr);
    }
    return removed;
  }
  return nullptr;
}

template class Registry<Prompt>;
template class Registry<Resource>;
template class Registry<ResourceProvider>;
template class Registry<ResourceTemplate>;
template class Registry<CompletionProvider>;
template class Registry<const ToolDefinition>;

}  // namespace CppMcpServer
