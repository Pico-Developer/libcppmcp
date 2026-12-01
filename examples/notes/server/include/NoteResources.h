// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceProvider.h"
#include "server/Rpc/ResourceTemplate.h"

#include "NoteStore.h"

#include <memory>
#include <string>
#include <vector>

namespace NotesServerExample {

/**
 * @brief A single note exposed as a readable resource at `note://<id>`.
 *
 * A Resource is read-only context addressed by a URI. The client reads it with
 * `resources/read`. Each NoteResource captures the note's id and reads the
 * latest body from the shared store when `read()` is called.
 */
class NoteResource final : public CppMcpServer::Resource {
 public:
  NoteResource(std::shared_ptr<NoteStore> store, const Note &note);

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override;

 private:
  static CppMcpServer::Resource::Params makeParams(const Note &note);
  std::shared_ptr<NoteStore> store_;
  std::string id_;
};

/**
 * @brief Lists notes dynamically for `resources/list` and `resources/read`.
 *
 * The set of notes changes at runtime, so a static resource list will not do.
 * A ResourceProvider is asked, per request, which resources exist and how to
 * read one by URI.
 */
class NoteResourceProvider final : public CppMcpServer::ResourceProvider {
 public:
  explicit NoteResourceProvider(std::shared_ptr<NoteStore> store);

  std::vector<std::shared_ptr<CppMcpServer::Resource>> listResources(
      const std::string &principal_key) override;

  std::shared_ptr<CppMcpServer::Resource> getResource(
      const std::string &principal_key, const std::string &uri) override;

 private:
  static CppMcpServer::ResourceProvider::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};

/**
 * @brief Advertises the `note://{id}` URI shape via resources/templates/list.
 *
 * A ResourceTemplate is pure metadata that tells a client how to build a
 * concrete note URI from an id.
 */
class NoteResourceTemplate final : public CppMcpServer::ResourceTemplate {
 public:
  NoteResourceTemplate();

 private:
  static CppMcpServer::ResourceTemplate::Params makeParams();
};

}  // namespace NotesServerExample
