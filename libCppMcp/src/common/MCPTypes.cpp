// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/MCPTypes.h"

#include "common/MCPDefines.h"
namespace CppMcp {

// Defaults the version so applications only need to set `name`. The value is
// data-driven from MCPDefines (kDefaultImplementationVersion).
Implementation::Implementation() : version(kDefaultImplementationVersion) {}

bool ClientCapabilities::has(const char *key) const {
  if (key == nullptr) {
    return false;
  }
  const std::string name(key);
  if (name == kCapabilityRoots) {
    return roots_jsonObj.has_value();
  }
  if (name == kCapabilitySampling) {
    return sampling.has_value();
  }
  if (name == kCapabilityElicitation) {
    return elicitation.has_value();
  }
  if (name == "experimental") {
    return !experimental_jsonObj.empty();
  }
  if (name == "extensions") {
    return !extensions_jsonObj.empty();
  }
  return additional_jsonval.find(name) != additional_jsonval.end();
}

bool ClientCapabilities::hasExtension(const std::string &id) const {
  return extensions_jsonObj.find(id) != extensions_jsonObj.end();
}

bool ClientCapabilities::supportsRoots() const {
  return roots_jsonObj.has_value();
}

bool ClientCapabilities::supportsSampling() const {
  return sampling.has_value();
}

bool ClientCapabilities::supportsSamplingTools() const {
  return sampling.has_value() && sampling->tools_jsonObj.has_value();
}

bool ClientCapabilities::supportsElicitation() const {
  return elicitation.has_value();
}

bool ClientCapabilities::supportsFormElicitation() const {
  if (!elicitation.has_value()) {
    return false;
  }
  return elicitation->form_jsonObj.has_value() ||
         (!elicitation->url_jsonObj.has_value() &&
          elicitation->additional_jsonval.empty());
}

bool ClientCapabilities::supportsUrlElicitation() const {
  return elicitation.has_value() && elicitation->url_jsonObj.has_value();
}

bool ClientCapabilities::supportsTasks() const {
  return hasExtension(kExtensionTasks);
}

const std::string *InputContext::findInputResponseJsonObj(
    const std::string &key) const {
  const auto found = inputResponses_jsonObj.find(key);
  return found == inputResponses_jsonObj.end() ? nullptr : &found->second;
}

ResourceContents ResourceContents::makeText(
    std::string uri, std::string text, std::optional<std::string> mimeType) {
  ResourceContents contents;
  contents.value = TextResourceContents{std::move(uri), std::move(text),
                                        std::move(mimeType), std::nullopt};
  return contents;
}

ResourceContents ResourceContents::makeBlob(
    std::string uri, std::string blob, std::optional<std::string> mimeType) {
  ResourceContents contents;
  contents.value = BlobResourceContents{std::move(uri), std::move(blob),
                                        std::move(mimeType), std::nullopt};
  return contents;
}

ContentBlock ContentBlock::makeText(std::string text) {
  ContentBlock content;
  content.value = TextContent{std::move(text), std::nullopt, std::nullopt};
  return content;
}

CallToolResult CallToolResult::makeText(
    std::string text, std::optional<std::string> structured_content_jsonval,
    bool isError) {
  CallToolResult result;
  result.content.push_back(ContentBlock::makeText(std::move(text)));
  result.structuredContent_jsonval = std::move(structured_content_jsonval);
  result.isError = isError;
  return result;
}

bool ServerCapabilities::has(const char *key) const {
  if (key == nullptr) {
    return false;
  }
  const std::string name(key);
  if (name == kCapabilityCompletions) {
    return completions_jsonObj.has_value();
  }
  if (name == "logging") {
    return logging_jsonObj.has_value();
  }
  if (name == kCapabilityPrompts) {
    return prompts.has_value();
  }
  if (name == kCapabilityResources) {
    return resources.has_value();
  }
  if (name == kCapabilityTools) {
    return tools.has_value();
  }
  if (name == "experimental") {
    return !experimental_jsonObj.empty();
  }
  if (name == "extensions") {
    return !extensions_jsonObj.empty();
  }
  return additional_jsonval.find(name) != additional_jsonval.end();
}

bool ServerCapabilities::hasExtension(const std::string &id) const {
  return extensions_jsonObj.find(id) != extensions_jsonObj.end();
}

}  // namespace CppMcp
