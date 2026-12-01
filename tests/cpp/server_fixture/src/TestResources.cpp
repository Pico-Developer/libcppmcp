// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/MRTR.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceProvider.h"
#include "server/Rpc/ResourceTemplate.h"

#include "TestFixtures.h"
#include "TestSupport.h"

#include <memory>
#include <string>
#include <utility>

namespace {
// Resources
// ============================================================================

/// @brief Static text resource that optionally streams read progress.
///
/// Backs resources/read for text content (resources.md) and, when
/// emit_progress is set, emits start/middle/done progress notifications
/// (progress.md). Also populates the optional resource metadata fields
/// (title, icons, annotations, _meta) for data-type coverage.
class StaticTextResource final : public CppMcpServer::Resource {
 public:
  StaticTextResource(std::string uri, std::string name, std::string text,
                     bool emit_progress)
      : CppMcpServer::Resource(makeParams(std::move(uri), std::move(name))),
        text_(std::move(text)),
        emit_progress_(emit_progress) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    if (emit_progress_) {
      sendProgress(ctx, 0.0, 1.0, "start");
      sendProgress(ctx, 0.5, 1.0, "middle");
      sendProgress(ctx, 1.0, 1.0, "done");
    }
    return testTextResourceResult(getUri(), text_, getMimeType(),
                                  CppMcp::CacheScope::Public);
  }

 private:
  static CppMcpServer::Resource::Params makeParams(std::string uri,
                                                   std::string name) {
    CppMcpServer::Resource::Params params;
    params.uri = std::move(uri);
    params.name = std::move(name);
    params.description = "Static test resource";
    params.mimeType = "text/plain";
    params.title = "Static Test Resource";
    params.icons.push_back(
        CppMcp::Icon{"test://icons/resource", "image/png", {}, std::nullopt});
    CppMcp::Annotations annotations;
    annotations.audience.push_back(CppMcp::MessageRole::Assistant);
    annotations.priority = 0.8;
    annotations.lastModified = "2026-07-28T00:00:00Z";
    params.annotations = std::move(annotations);
    params.meta_jsonObj = R"({"testMetadata":true})";
    return params;
  }

  std::string text_;
  bool emit_progress_ = false;
};

/// @brief Resource whose read() side-effects a custom notification + update.
///
/// On read it emits a custom server->client notification and calls
/// notifyUpdated() to fan out notifications/resources/updated to subscribers
/// (resources.md subscriptions), letting the client assert resource-originated
/// notifications.
class NotificationResource final : public CppMcpServer::Resource {
 public:
  NotificationResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    jsoncons::json params(jsoncons::json_object_arg);
    params["surface"] = "resource";
    params["uri"] = getUri();
    const bool sent = sendNotification(ctx, "notifications/test/resource",
                                       testJsonObject(params));
    const bool updated = notifyUpdated();

    return testTextResourceResult(
        getUri(),
        sent ? (updated ? "notification sent and update emitted"
                        : "notification sent")
             : "notification not sent",
        getMimeType());
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://notify/resource";
    params.name = "notify_resource";
    params.description =
        "Resource that emits a custom notification through the "
        "Resource base helper";
    params.mimeType = "text/plain";
    return params;
  }
};

/// @brief Resource returning a JSON object (mimeType application/json).
///
/// Verifies a Resource can explicitly expose serialized JSON as text.
class StaticJsonResource final : public CppMcpServer::Resource {
 public:
  StaticJsonResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    (void)ctx;
    jsoncons::json obj(jsoncons::json_object_arg);
    obj["k"] = "v";
    obj["n"] = 1;
    return testTextResourceResult(getUri(), testJsonCompact(obj), getMimeType(),
                                  CppMcp::CacheScope::Public);
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://static/json";
    params.name = "static_json";
    params.description = "Static JSON resource explicitly serialized to text";
    params.mimeType = "application/json";
    return params;
  }
};

/// @brief Resource returning base64 blob content.
///
/// Verifies resources.md binary-content handling: when a "blob" field is
/// present the typed result emits exactly one BlobResourceContents value.
class StaticBlobResource final : public CppMcpServer::Resource {
 public:
  StaticBlobResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    (void)ctx;
    CppMcp::ReadResourceResult result;
    result.contents.push_back(CppMcp::ResourceContents::makeBlob(
        getUri(), "aGVsbG8=", getMimeType()));
    result.cacheScope = CppMcp::CacheScope::Public;
    return result;
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://static/blob";
    params.name = "static_blob";
    params.description = "Static blob (base64) resource";
    params.mimeType = "application/octet-stream";
    params.size = 12;
    return params;
  }
};

/// @brief Resource that drives the MRTR sampling flow.
///
/// Mirrors TestSamplingTool but for resources/read: the first read returns an
/// input_required result with a sampling/createMessage request; the retry reads
/// the CreateMessageResult from inputResponses and returns it as text content.
class TestSamplingResource final : public CppMcpServer::Resource {
 public:
  TestSamplingResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    if (const std::string *resp = ctx.findInputResponseJsonObj("q")) {
      const std::optional<CppMcp::CreateMessageResult> sampled =
          CppMcp::parseCreateMessageResult(*resp);
      return testTextResourceResult(
          getUri(),
          sampled.has_value() && !sampled->contents.empty()
              ? sampled->contents.front().text().value_or(std::string())
              : std::string("(none)"),
          getMimeType());
    }

    if (!ctx.clientCapabilities.supportsSampling()) {
      return testTextResourceResult(getUri(), "sampling unsupported",
                                    getMimeType());
    }

    CppMcp::CreateMessageParams params;
    params.maxTokens = 64;
    CppMcp::SamplingMessage msg;
    msg.role = CppMcp::MessageRole::User;
    msg.contents.push_back(
        CppMcp::SamplingContent::makeText("Describe this file."));
    params.messages.push_back(std::move(msg));
    return CppMcp::requestSampling("q", params, std::string("resource"));
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://sampling/resource";
    params.name = "sampling_resource";
    params.description =
        "Resource resolved via an LLM sample using MRTR (test).";
    params.mimeType = "text/plain";
    return params;
  }
};

/// @brief Resource that requests user elicitation through MRTR.
class TestElicitationResource final : public CppMcpServer::Resource {
 public:
  TestElicitationResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    if (const std::string *resp = ctx.findInputResponseJsonObj("e")) {
      return testTextResourceResult(getUri(), *resp, getMimeType());
    }
    if (!ctx.clientCapabilities.supportsFormElicitation()) {
      return testTextResourceResult(getUri(), "elicitation unsupported",
                                    getMimeType());
    }

    CppMcp::ElicitRequest request;
    request.message = "Choose resource variant.";
    request.requestedSchema_jsonObj = std::string{
        R"({"type":"object","properties":{"variant":{"type":"string"}}})"};
    return CppMcp::requestElicitation("e", request,
                                      std::string("resource-elicitation"));
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://elicitation/resource";
    params.name = "elicitation_resource";
    params.description = "Resource resolved via elicitation MRTR (test).";
    params.mimeType = "text/plain";
    return params;
  }
};

/// @brief Resource that requests client roots through MRTR.
class TestRootsResource final : public CppMcpServer::Resource {
 public:
  TestRootsResource() : CppMcpServer::Resource(makeParams()) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    if (const std::string *resp = ctx.findInputResponseJsonObj("r")) {
      return testTextResourceResult(getUri(), *resp, getMimeType());
    }
    if (!ctx.clientCapabilities.supportsRoots()) {
      return testTextResourceResult(getUri(), "roots unsupported",
                                    getMimeType());
    }
    return CppMcp::requestRoots("r", std::string("resource-roots"));
  }

 private:
  static CppMcpServer::Resource::Params makeParams() {
    CppMcpServer::Resource::Params params;
    params.uri = "test://roots/resource";
    params.name = "roots_resource";
    params.description =
        "Resource resolved using client roots via MRTR (test).";
    params.mimeType = "text/plain";
    return params;
  }
};

/// @brief Dynamic resource provider serving on-demand resources by URI prefix.
///
/// Backs resources/list and resources/read for resources that are not
/// statically registered (resources.md). Resolves both the dynamic
/// "test://dynamic/" prefix (also listed) and the "test://templated/" prefix
/// produced by the resource template below.
class TestResourceProvider final : public CppMcpServer::ResourceProvider {
 public:
  TestResourceProvider() : CppMcpServer::ResourceProvider(makeParams()) {}

  std::vector<std::shared_ptr<CppMcpServer::Resource>> listResources(
      const std::string &principal_key) override {
    (void)principal_key;
    std::vector<std::shared_ptr<CppMcpServer::Resource>> out;
    out.push_back(makeText("test://dynamic/a", "dynamic_a", "A"));
    out.push_back(makeText("test://dynamic/b", "dynamic_b", "B"));
    return out;
  }

  std::shared_ptr<CppMcpServer::Resource> getResource(
      const std::string &principal_key, const std::string &uri) override {
    (void)principal_key;
    if (uri.rfind("test://dynamic/", 0) == 0) {
      const std::string tail =
          uri.substr(std::string("test://dynamic/").size());
      return makeText(uri, "dynamic_" + tail, tail);
    }
    if (uri.rfind("test://templated/", 0) == 0) {
      const std::string tail =
          uri.substr(std::string("test://templated/").size());
      return makeText(uri, "templated_" + tail, "templated:" + tail);
    }
    return nullptr;
  }

 private:
  static CppMcpServer::ResourceProvider::Params makeParams() {
    CppMcpServer::ResourceProvider::Params params;
    params.name = "test_dynamic_resources";
    params.description = "Provides dynamic and template-backed test resources.";
    return params;
  }

  std::shared_ptr<CppMcpServer::Resource> makeText(const std::string &uri,
                                                   const std::string &name,
                                                   const std::string &text) {
    auto r = std::make_shared<StaticTextResource>(uri, name, text, false);
    return r;
  }
};

/// @brief Resource template advertising a URI with a `{name}` variable.
///
/// Backs resources/templates/list (resources.md): advertises a URI template
/// plus optional metadata (title, icons, annotations, _meta). Clients expand
/// the template before asking TestResourceProvider to read the concrete URI.
class TestResourceTemplate final : public CppMcpServer::ResourceTemplate {
 public:
  TestResourceTemplate() : CppMcpServer::ResourceTemplate(makeParams()) {}

 private:
  static CppMcpServer::ResourceTemplate::Params makeParams() {
    CppMcpServer::ResourceTemplate::Params params;
    params.uriTemplate = "test://templated/{name}";
    params.name = "templated_resource";
    params.description = "Template that maps name -> test://templated/<name>";
    params.mimeType = "text/plain";
    params.title = "Templated Test Resource";
    params.icons.push_back(CppMcp::Icon{
        "test://icons/resource-template", "image/png", {}, std::nullopt});
    CppMcp::Annotations annotations;
    annotations.audience.push_back(CppMcp::MessageRole::User);
    annotations.priority = 0.5;
    annotations.lastModified = "2026-07-28T00:00:00Z";
    params.annotations = std::move(annotations);
    params.meta_jsonObj = R"({"templateMetadata":true})";
    return params;
  }
};

}  // namespace

void registerTestResources(CppMcpServer::MCPServer &server) {
  server.registerObject(std::make_shared<StaticTextResource>(
      "test://static/text", "static_text", "hello", true));
  server.registerObject(std::make_shared<NotificationResource>());
  server.registerObject(std::make_shared<StaticJsonResource>());
  server.registerObject(std::make_shared<StaticBlobResource>());
  server.registerObject(std::make_shared<TestSamplingResource>());
  server.registerObject(std::make_shared<TestElicitationResource>());
  server.registerObject(std::make_shared<TestRootsResource>());
  server.registerObject(std::make_shared<TestResourceProvider>());
  server.registerObject(std::make_shared<TestResourceTemplate>());
}
