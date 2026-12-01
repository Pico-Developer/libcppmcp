// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "NoteResources.h"

#include "server/helper/ResourceHelper.h"

namespace NotesServerExample {

// NoteResource
// ============================================================================

CppMcpServer::Resource::Params NoteResource::makeParams(const Note &note) {
  CppMcpServer::Resource::Params params;
  params.uri = "note://" + note.id;
  params.name = note.title.empty() ? note.id : note.title;
  params.description = "Note " + note.id;
  params.mimeType = "text/plain";
  return params;
}

NoteResource::NoteResource(std::shared_ptr<NoteStore> store, const Note &note)
    : CppMcpServer::Resource(makeParams(note)),
      store_(std::move(store)),
      id_(note.id) {}

std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
NoteResource::read(const CppMcp::InputContext &ctx) {
  (void)ctx;
  // Read the freshest copy from the store at read time.
  const std::optional<Note> note = store_->get(id_);
  if (!note.has_value()) {
    // ResourceHelper builds a ReadResourceResult with one TextResourceContents,
    // cacheScope=Public, and the required ttlMs. The manual alternative is to
    // construct those fields directly.
    return CppMcpServer::ResourceHelper::textResult(
        getUri(), "(note was deleted)", getMimeType(),
        CppMcp::CacheScope::Public);
  }
  // Equivalent manual shape:
  // CppMcp::ReadResourceResult result;
  // result.contents.push_back(CppMcp::ResourceContents::makeText(
  //     getUri(), note->title + "\n\n" + note->body, getMimeType()));
  // result.cacheScope = CppMcp::CacheScope::Public;
  // result.ttlMs = 0;
  // return result;
  // The typed result serializes to:
  // {"resultType":"complete","ttlMs":0,"cacheScope":"public",
  //  "contents":[{"uri":"note://<id>","mimeType":"text/plain",
  //               "text":"<title>\n\n<body>"}]}
  return CppMcpServer::ResourceHelper::textResult(
      getUri(), note->title + "\n\n" + note->body, getMimeType(),
      CppMcp::CacheScope::Public);
}

// NoteResourceProvider
// ============================================================================

CppMcpServer::ResourceProvider::Params NoteResourceProvider::makeParams() {
  CppMcpServer::ResourceProvider::Params params;
  params.name = "notes";
  params.description = "Provides notes that currently exist in the note store.";
  return params;
}

NoteResourceProvider::NoteResourceProvider(std::shared_ptr<NoteStore> store)
    : CppMcpServer::ResourceProvider(makeParams()), store_(std::move(store)) {}

std::vector<std::shared_ptr<CppMcpServer::Resource>>
NoteResourceProvider::listResources(const std::string &principal_key) {
  (void)principal_key;
  std::vector<std::shared_ptr<CppMcpServer::Resource>> out;
  for (const Note &note : store_->list()) {
    out.push_back(std::make_shared<NoteResource>(store_, note));
  }
  return out;
}

std::shared_ptr<CppMcpServer::Resource> NoteResourceProvider::getResource(
    const std::string &principal_key, const std::string &uri) {
  (void)principal_key;
  // URIs look like "note://<id>"; pull the id back out and build a resource.
  const std::string prefix = "note://";
  if (uri.rfind(prefix, 0) != 0) {
    return nullptr;
  }
  const std::string id = uri.substr(prefix.size());
  const std::optional<Note> note = store_->get(id);
  if (!note.has_value()) {
    return nullptr;
  }
  return std::make_shared<NoteResource>(store_, *note);
}

// NoteResourceTemplate
// ============================================================================

CppMcpServer::ResourceTemplate::Params NoteResourceTemplate::makeParams() {
  CppMcpServer::ResourceTemplate::Params params;
  params.uriTemplate = "note://{id}";
  params.name = "note";
  params.description = "A note addressed by its id.";
  params.mimeType = "text/plain";
  return params;
}

NoteResourceTemplate::NoteResourceTemplate()
    : CppMcpServer::ResourceTemplate(makeParams()) {}

}  // namespace NotesServerExample
