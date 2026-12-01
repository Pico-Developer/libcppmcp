// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"
#include "private/server/ProgressRegistry.h"
#include "private/server/Transport/MCPOAuthInternal.h"

#include "common/MCPDefines.h"
#include "server/Handler/MethodHandler.h"
#include "server/Handler/RequestContext.h"
#include "server/RequestStateProtection.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceTemplate.h"
#include "server/Rpc/Tool.h"
#include "server/Transport/MCPOAuth.h"
#include "server/Transport/Transport.h"

#include "TestFixtures.h"
#include "TestSupport.h"

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

class SelftestTransport final : public CppMcpServer::Transport {
 public:
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override {
    (void)stream_key;
    sent_messages_.emplace_back(message_jsonObj);
    return true;
  }

  void start() override {}

  std::optional<jsoncons::json> dispatch(const jsoncons::json &request) const {
    if (!messageHandler()) {
      return std::nullopt;
    }
    const std::optional<std::string> response =
        messageHandler()(CppMcp::dumpCompact(request));
    return response.has_value() ? CppMcp::parseJson(*response) : std::nullopt;
  }

  AdmitOutcome admit(std::string_view request_jsonObj) const {
    return admitRequest(
        "custom-test", request_jsonObj, [](std::string_view payload_jsonval) {
          CppMcpServer::AuthContext context;
          context.transport = "custom-test";
          context.payload_jsonval = std::string(payload_jsonval);
          return context;
        });
  }

 private:
  std::vector<std::string> sent_messages_;
};

class BlockingSelftestTransport final : public CppMcpServer::Transport {
 public:
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override {
    (void)stream_key;
    (void)message_jsonObj;
    return true;
  }

  void start() override {
    std::unique_lock<std::mutex> lock(mutex_);
    started_ = true;
    condition_.notify_all();
    condition_.wait(lock, [this] { return stopping_; });
  }

 private:
  void requestStop() override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    condition_.notify_all();
  }

 public:
  bool waitUntilStarted() {
    std::unique_lock<std::mutex> lock(mutex_);
    return condition_.wait_for(lock, std::chrono::seconds(3),
                               [this] { return started_; });
  }

  std::mutex mutex_;
  std::condition_variable condition_;
  bool started_ = false;
  bool stopping_ = false;
};

class ThrowingStopSelftestTransport final : public CppMcpServer::Transport {
 public:
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override {
    (void)stream_key;
    (void)message_jsonObj;
    return true;
  }

  void start() override {}

 private:
  void requestStop() override {
    if (!threw_) {
      threw_ = true;
      throw std::runtime_error("scripted stop failure");
    }
  }

  bool threw_ = false;
};

class SelftestTool final : public CppMcpServer::Tool {
 public:
  explicit SelftestTool(std::string name)
      : CppMcpServer::Tool(makeParams(std::move(name))) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    return CppMcp::CallToolResult();
  }

 private:
  static CppMcpServer::Tool::Params makeParams(std::string name) {
    CppMcpServer::Tool::Params params;
    params.name = std::move(name);
    params.description = "Server selftest tool.";
    params.inputSchema_jsonObj =
        R"({"type":"object","additionalProperties":false})";
    return params;
  }
};

class BlockingExecutionTool final : public CppMcpServer::Tool {
 public:
  BlockingExecutionTool() : CppMcpServer::Tool(makeParams()) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    std::unique_lock<std::mutex> lock(mutex_);
    entered_ = true;
    condition_.notify_all();
    condition_.wait(lock, [this] { return released_; });
    return CppMcp::CallToolResult::makeText("completed");
  }

  bool waitUntilEntered() {
    std::unique_lock<std::mutex> lock(mutex_);
    return condition_.wait_for(lock, std::chrono::seconds(3),
                               [this] { return entered_; });
  }

  void release() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      released_ = true;
    }
    condition_.notify_all();
  }

 private:
  static CppMcpServer::Tool::Params makeParams() {
    CppMcpServer::Tool::Params params;
    params.name = "blocking_execution";
    params.description = "Blocks until the lifecycle selftest releases it.";
    params.inputSchema_jsonObj =
        R"({"type":"object","additionalProperties":false})";
    return params;
  }

  std::mutex mutex_;
  std::condition_variable condition_;
  bool entered_ = false;
  bool released_ = false;
};

class BoundaryValidationTool final : public CppMcpServer::Tool {
 public:
  explicit BoundaryValidationTool(CppMcpServer::Tool::Params params)
      : CppMcpServer::Tool(std::move(params)) {}

  std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult> execute(
      const CppMcp::InputContext &ctx,
      const std::string &arguments_jsonObj) override {
    (void)ctx;
    (void)arguments_jsonObj;
    return CppMcp::CallToolResult();
  }
};

CppMcpServer::Tool::Params makeBoundaryValidationParams() {
  CppMcpServer::Tool::Params params;
  params.name = "boundary_validation";
  params.inputSchema_jsonObj =
      std::string{R"({"type":"object","properties":{}})"};
  return params;
}

bool rejectsBoundaryValidationParams(CppMcpServer::Tool::Params params) {
  try {
    BoundaryValidationTool tool(std::move(params));
    return false;
  } catch (const std::invalid_argument &) {
    return true;
  }
}

jsoncons::json toolCallRequest(const std::string &id,
                               const std::string &tool_name) {
  jsoncons::json request(jsoncons::json_object_arg);
  request[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  request[CppMcp::kKeyId] = id;
  request[CppMcp::kKeyMethod] =
      CppMcp::toString(CppMcp::MethodNames::ToolsCall);
  request[CppMcp::kKeyParams][CppMcp::kKeyMeta][CppMcp::kMetaProtocolVersion] =
      CppMcp::kDefaultMcpProtocolVersion;
  request[CppMcp::kKeyParams][CppMcp::kKeyMeta]
         [CppMcp::kMetaClientCapabilities] = jsoncons::json::object();
  request[CppMcp::kKeyParams]["name"] = tool_name;
  request[CppMcp::kKeyParams]["arguments"] = jsoncons::json::object();
  return request;
}

void dispatchSelftestRequest(const SelftestTransport *transport,
                             const jsoncons::json &request,
                             std::optional<jsoncons::json> *response) {
  *response = transport->dispatch(request);
}

class SelftestResource final : public CppMcpServer::Resource {
 public:
  SelftestResource(std::string name, std::string uri)
      : CppMcpServer::Resource(makeParams(std::move(name), std::move(uri))) {}

  std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult> read(
      const CppMcp::InputContext &ctx) override {
    (void)ctx;
    CppMcp::ReadResourceResult result;
    result.contents.push_back(
        CppMcp::ResourceContents::makeText(getUri(), "selftest"));
    return result;
  }

 private:
  static CppMcpServer::Resource::Params makeParams(std::string name,
                                                   std::string uri) {
    CppMcpServer::Resource::Params params;
    params.name = std::move(name);
    params.uri = std::move(uri);
    return params;
  }
};

class SelftestResourceTemplate final : public CppMcpServer::ResourceTemplate {
 public:
  SelftestResourceTemplate(std::string name, std::string uri_template)
      : CppMcpServer::ResourceTemplate(
            makeParams(std::move(name), std::move(uri_template))) {}

 private:
  static CppMcpServer::ResourceTemplate::Params makeParams(
      std::string name, std::string uri_template) {
    CppMcpServer::ResourceTemplate::Params params;
    params.name = std::move(name);
    params.uriTemplate = std::move(uri_template);
    return params;
  }
};

class SelftestMethodHandler final : public CppMcpServer::MethodHandler {
 public:
  SelftestMethodHandler()
      : MethodHandler({"selftest/malformed", "selftest/malformed-meta",
                       "selftest/malformed-result-type"}) {}

  Result handle(const CppMcpServer::RequestContext &ctx,
                const std::string &params) override {
    (void)params;
    if (ctx.method == "selftest/malformed-meta") {
      return R"({"_meta":[]})";
    }
    if (ctx.method == "selftest/malformed-result-type") {
      return R"({"resultType":7})";
    }
    return std::string{"{"};
  }
};
// Server-side unit checks that need no transport. Exercises the MRTR
// requestState protection helpers (server-owned crypto: a server signs/encrypts
// the continuation state it hands out and verifies it on retry). Run via
// `--selftest`; prints the first failure and returns a non-zero exit code.
static int runSelftest() {
  int failures = 0;
  auto check = [&](bool ok, const char *what) {
    if (!ok) {
      std::cerr << "selftest FAILED: " << what << "\n";
      ++failures;
    }
  };

  {
    BoundaryValidationTool valid_tool(makeBoundaryValidationParams());
    check(testParseJsonObject(valid_tool.getInputSchemaJsonObj()).is_object(),
          "valid serialized Tool schema should parse at construction");

    CppMcpServer::Tool::Params malformed_input = makeBoundaryValidationParams();
    malformed_input.inputSchema_jsonObj = std::string{"{"};
    check(rejectsBoundaryValidationParams(std::move(malformed_input)),
          "malformed serialized inputSchema should be rejected");

    CppMcpServer::Tool::Params array_input = makeBoundaryValidationParams();
    array_input.inputSchema_jsonObj = "[]";
    check(rejectsBoundaryValidationParams(std::move(array_input)),
          "non-object serialized inputSchema should be rejected");

    CppMcpServer::Tool::Params wrong_input_type =
        makeBoundaryValidationParams();
    wrong_input_type.inputSchema_jsonObj = R"({"type":"array"})";
    check(rejectsBoundaryValidationParams(std::move(wrong_input_type)),
          "non-object Tool argument schema should be rejected");

    CppMcpServer::Tool::Params unsupported_dialect =
        makeBoundaryValidationParams();
    unsupported_dialect.inputSchema_jsonObj = std::string{
        R"({"$schema":"http://json-schema.org/draft-07/schema#","type":"object"})"};
    check(rejectsBoundaryValidationParams(std::move(unsupported_dialect)),
          "unsupported Tool schema dialect should be rejected");

    CppMcpServer::Tool::Params malformed_output =
        makeBoundaryValidationParams();
    malformed_output.outputSchema_jsonObj = "null";
    check(rejectsBoundaryValidationParams(std::move(malformed_output)),
          "non-object serialized outputSchema should be rejected");

    CppMcpServer::Tool::Params invalid_icon = makeBoundaryValidationParams();
    invalid_icon.icons.push_back(
        CppMcp::Icon{"not a URI", std::nullopt, {}, std::nullopt});
    check(rejectsBoundaryValidationParams(std::move(invalid_icon)),
          "invalid typed RPC icon should be rejected");

    CppMcpServer::Tool::Params malformed_meta = makeBoundaryValidationParams();
    malformed_meta.meta_jsonObj = "[]";
    check(rejectsBoundaryValidationParams(std::move(malformed_meta)),
          "non-object serialized RPC metadata should be rejected");

    CppMcpServer::Tool::Params reserved_meta = makeBoundaryValidationParams();
    reserved_meta.meta_jsonObj = R"({"io.modelcontextprotocol/internal":true})";
    check(rejectsBoundaryValidationParams(std::move(reserved_meta)),
          "reserved application RPC metadata should be rejected");
  }

  CppMcpServer::RequestStateBinding binding;
  binding.protocol_version = CppMcp::kDefaultMcpProtocolVersion;
  binding.principal = "alice";
  binding.method = "tools/call";
  binding.ttl_seconds = 300;
  binding.request_digest = "sha256:test-request";

  // Bound HMAC-SHA256 round-trip.
  const std::string hmac_secret = "0123456789abcdef0123456789abcdef";
  check(CppMcpServer::protectRequestStateHmacSha256("server-state", "secret",
                                                    binding)
            .empty(),
        "HMAC protect should reject a short secret");
  check(CppMcpServer::protectRequestStateHmacSha256(
            "server-state", hmac_secret, CppMcpServer::RequestStateBinding{})
            .empty(),
        "HMAC protect should reject a missing replay binding");
  const std::string signed_state = CppMcpServer::protectRequestStateHmacSha256(
      "server-state", hmac_secret, binding);
  check(!signed_state.empty(), "HMAC protect should produce a non-empty token");
  const auto recovered = CppMcpServer::verifyProtectedRequestStateHmacSha256(
      signed_state, hmac_secret, binding);
  check(recovered.has_value() && *recovered == "server-state",
        "HMAC verify should recover the original payload");
  check(!CppMcpServer::verifyProtectedRequestStateHmacSha256(
             signed_state + "tamper", hmac_secret, binding)
             .has_value(),
        "HMAC verify should reject a tampered token");
  check(!CppMcpServer::verifyProtectedRequestStateHmacSha256(signed_state,
                                                             "wrong", binding)
             .has_value(),
        "HMAC verify should reject a wrong secret");
  CppMcpServer::RequestStateBinding wrong_hmac_principal = binding;
  wrong_hmac_principal.principal = "mallory";
  check(!CppMcpServer::verifyProtectedRequestStateHmacSha256(
             signed_state, hmac_secret, wrong_hmac_principal)
             .has_value(),
        "HMAC verify should reject a mismatched binding");
  CppMcpServer::RequestStateBinding anonymous_binding = binding;
  anonymous_binding.principal.clear();
  check(!CppMcpServer::verifyProtectedRequestStateHmacSha256(
             signed_state, hmac_secret, anonymous_binding)
             .has_value(),
        "HMAC verify should not treat anonymous principal as a wildcard");

  // AES-256-GCM (confidentiality + integrity) round-trip with binding.
  const std::string secret32 = "0123456789abcdef0123456789abcdef";
  check(CppMcpServer::protectRequestStateAes256Gcm(
            "secret-payload", secret32, CppMcpServer::RequestStateBinding{})
            .empty(),
        "AEAD protect should reject a missing replay binding");
  const std::string sealed = CppMcpServer::protectRequestStateAes256Gcm(
      "secret-payload", secret32, binding);
  check(!sealed.empty(), "AEAD protect should produce a non-empty token");
  check(sealed.find("secret-payload") == std::string::npos,
        "AEAD token must not leak the plaintext payload");
  const auto opened = CppMcpServer::verifyProtectedRequestStateAes256Gcm(
      sealed, secret32, binding);
  check(opened.has_value() && *opened == "secret-payload",
        "AEAD verify should decrypt the original payload");
  CppMcpServer::RequestStateBinding wrong_principal = binding;
  wrong_principal.principal = "mallory";
  check(!CppMcpServer::verifyProtectedRequestStateAes256Gcm(sealed, secret32,
                                                            wrong_principal)
             .has_value(),
        "AEAD verify should reject a mismatched principal binding");
  check(!CppMcpServer::verifyProtectedRequestStateAes256Gcm(
             sealed, secret32, CppMcpServer::RequestStateBinding{})
             .has_value(),
        "AEAD verify should reject a missing replay binding");

  const std::string anonymous_sealed =
      CppMcpServer::protectRequestStateAes256Gcm("anonymous-state", secret32,
                                                 anonymous_binding);
  check(!anonymous_sealed.empty(),
        "AEAD protect should support an explicitly anonymous binding");
  check(
      !CppMcpServer::verifyProtectedRequestStateAes256Gcm(anonymous_sealed,
                                                          secret32, binding)
           .has_value(),
      "AEAD verify should reject anonymous state for an authenticated caller");

  auto transport = std::make_shared<SelftestTransport>();
  CppMcpServer::ServerCreateInfo server_info;
  server_info.implementation.name = "empty-selftest";
  server_info.implementation.version = "1.0";
  server_info.transportKind = CppMcp::TransportKind::Custom;
  server_info.customTransport = transport;
  CppMcpServer::MCPServer empty_server(std::move(server_info));
  const CppMcpServer::Transport::AdmitOutcome malformed_admission =
      transport->admit("{");
  check(malformed_admission.action ==
                CppMcpServer::Transport::AdmitAction::Reject &&
            !malformed_admission.request_jsonObj.has_value() &&
            malformed_admission.denial_jsonObj.has_value() &&
            CppMcp::parseJson(*malformed_admission.denial_jsonObj).has_value(),
        "custom transport admission should reject malformed serialized JSON");
  check(!empty_server.registerExperimentalCapability("invalid", "[]"),
        "experimental capability should reject a non-object payload");
  check(empty_server.registerExperimentalCapability("valid",
                                                    R"({"enabled":true})"),
        "experimental capability should accept a serialized object");
  const auto experimental = empty_server.experimentalCapabilitiesJsonObj();
  check(experimental.size() == 1 &&
            experimental.at("valid") == R"({"enabled":true})",
        "experimental capability getter should return neutral objects");
  check(empty_server.unregisterExperimentalCapability("valid"),
        "experimental capability should unregister by key");

  jsoncons::json discover(jsoncons::json_object_arg);
  discover[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  discover[CppMcp::kKeyId] = "discover-empty";
  discover[CppMcp::kKeyMethod] =
      CppMcp::toString(CppMcp::MethodNames::ServerDiscover);
  discover[CppMcp::kKeyParams][CppMcp::kKeyMeta][CppMcp::kMetaProtocolVersion] =
      CppMcp::kDefaultMcpProtocolVersion;
  discover[CppMcp::kKeyParams][CppMcp::kKeyMeta][CppMcp::kMetaClientInfo]
          ["name"] = "selftest";
  discover[CppMcp::kKeyParams][CppMcp::kKeyMeta][CppMcp::kMetaClientInfo]
          ["version"] = "1.0";
  discover[CppMcp::kKeyParams][CppMcp::kKeyMeta]
          [CppMcp::kMetaClientCapabilities] = jsoncons::json::object();

  std::string serialized_discover = CppMcp::dumpCompact(discover);
  const CppMcpServer::Transport::AdmitOutcome admitted_discovery =
      transport->admit(serialized_discover);
  serialized_discover.assign("{");
  check(admitted_discovery.action ==
                CppMcpServer::Transport::AdmitAction::DispatchExpectResponse &&
            admitted_discovery.request_jsonObj.has_value() &&
            CppMcp::parseJson(*admitted_discovery.request_jsonObj).has_value(),
        "custom transport admission should return an owned serialized request");

  const std::optional<jsoncons::json> empty_discovery =
      transport->dispatch(discover);
  check(empty_discovery.has_value(),
        "empty server discovery should return a response");
  if (empty_discovery.has_value()) {
    const jsoncons::json result = empty_discovery->get_value_or<jsoncons::json>(
        CppMcp::kKeyResult, jsoncons::json::object());
    const jsoncons::json capabilities = result.get_value_or<jsoncons::json>(
        "capabilities", jsoncons::json::object());
    check(capabilities.empty(),
          "empty server must not advertise unavailable capabilities");
    check(result
              .get_value_or<jsoncons::json>(CppMcp::kKeyMeta,
                                            jsoncons::json::object())
              .contains(CppMcp::kMetaServerInfo),
          "every success result should carry serverInfo metadata");
  }

  auto registered_tool = std::make_shared<SelftestTool>("selftest_tool");
  check(empty_server.registerObject(registered_tool),
        "valid tool registration should succeed");
  check(!empty_server.registerObject(registered_tool),
        "registering the same tool twice should fail");
  check(!empty_server.registerObject(
            std::make_shared<SelftestTool>("selftest_tool")),
        "duplicate tool names should be rejected");
  check(
      !empty_server.registerObject(std::make_shared<SelftestTool>("bad name")),
      "invalid tool registration should report failure");
  check(!empty_server.registerObject(
            std::make_shared<SelftestResource>("", "test://unnamed")),
        "resource registration should require a schema-valid name");
  check(!empty_server.registerObject(
            std::make_shared<SelftestResourceTemplate>("", "test://{name}")),
        "resource template registration should require a schema-valid name");
  check(!empty_server.registerObject(std::make_shared<SelftestResourceTemplate>(
            "invalid_template", "test://{name:0}")),
        "resource template registration should reject invalid RFC 6570 syntax");
  check(empty_server.unregisterObject(registered_tool),
        "registered tool should unregister by identity");
  check(!empty_server.unregisterObject(registered_tool),
        "unregistering a stale tool should fail");
  check(empty_server.registerObject(registered_tool),
        "an unregistered Tool should register again");
  check(empty_server.unregisterObject(registered_tool),
        "a re-registered Tool should unregister cleanly");
  check(empty_server.registerObject(
            std::make_shared<SelftestTool>("replacement_tool")),
        "destroying an unregistered Tool must not corrupt later registration");
  auto blocking_tool = std::make_shared<BlockingExecutionTool>();
  check(empty_server.registerObject(blocking_tool),
        "blocking Tool registration should succeed");
  std::optional<jsoncons::json> blocking_response;
  const jsoncons::json blocking_request =
      toolCallRequest("blocking-call", blocking_tool->getName());
  std::thread blocking_call(dispatchSelftestRequest, transport.get(),
                            std::cref(blocking_request), &blocking_response);
  check(blocking_tool->waitUntilEntered(),
        "blocking Tool call should enter application execution");
  check(empty_server.unregisterObject(blocking_tool),
        "an in-flight Tool should unregister by identity");
  blocking_tool->release();
  blocking_call.join();
  check(blocking_response.has_value() &&
            blocking_response->contains(CppMcp::kKeyResult),
        "an in-flight Tool call must complete after unregister");
  CppMcpServer::ProgressRegistry progress_registry;
  progress_registry.activate("s:selftest", jsoncons::json("progress"));
  check(!progress_registry.record("s:selftest", jsoncons::json("progress"),
                                  std::numeric_limits<double>::quiet_NaN()),
        "progress registry should reject NaN");
  check(!progress_registry.record("s:selftest", jsoncons::json("progress"),
                                  std::numeric_limits<double>::infinity()),
        "progress registry should reject infinity");
  check(CppMcp::isValidUriTemplate("test://{/path*}{?query,limit:2}"),
        "URI template validator should accept operators and modifiers");
  check(CppMcp::isValidUriTemplate("relative/{value}"),
        "URI template validator should accept relative templates");
  check(!CppMcp::isValidUriTemplate("test://{}"),
        "URI template validator should reject empty expressions");
  check(!CppMcp::isValidUriTemplate("test://{name,,other}"),
        "URI template validator should reject empty variables");
  check(!CppMcp::isValidUriTemplate("test://{name:0}"),
        "URI template validator should reject invalid prefixes");
  progress_registry.activate("s:a|s:b", jsoncons::json("c"));
  progress_registry.activate("s:a", jsoncons::json("b|s:c"));
  check(progress_registry.record("s:a|s:b", jsoncons::json("c"), 1.0),
        "first delimiter-bearing progress key should remain active");
  check(progress_registry.record("s:a", jsoncons::json("b|s:c"), 1.0),
        "distinct delimiter-bearing progress keys must not collide");

  CppMcpServer::RateLimitConfig limiter_config;
  limiter_config.enabled = true;
  limiter_config.scope = CppMcpServer::RateLimitScope::Principal;
  limiter_config.default_rule.enabled = true;
  limiter_config.default_rule.capacity = 1;
  limiter_config.default_rule.refill_per_second = 0.0;
  CppMcpServer::RateLimiter limiter(limiter_config);
  CppMcpServer::RateLimitRequest first_bucket;
  first_bucket.principal = "alice|tools/call";
  first_bucket.method = "resources/read";
  first_bucket.extra_key = "x";
  CppMcpServer::RateLimitRequest second_bucket;
  second_bucket.principal = "alice";
  second_bucket.method = "tools/call|resources/read";
  second_bucket.extra_key = "x";
  check(limiter.checkAndConsume(first_bucket).allowed &&
            limiter.checkAndConsume(second_bucket).allowed,
        "structured rate-limit bucket keys must not collide");
  check(!limiter.checkAndConsume(first_bucket).allowed,
        "rate-limit bucket should deny after capacity is consumed");
  limiter.setConfig(limiter_config);
  check(limiter.checkAndConsume(first_bucket).allowed,
        "replacing rate-limit config should reset stale bucket state");
  CppMcpServer::RateLimitRule method_rule;
  method_rule.enabled = true;
  method_rule.capacity = 2;
  limiter.setMethodRule(first_bucket.method, method_rule);
  check(limiter.checkAndConsume(first_bucket).allowed,
        "replacing a method rule should reset stale bucket state");

  // Bucket-map bounding (memory-exhaustion guard): a non-refilling bucket that
  // has spent its capacity must keep denying even after a flood of distinct
  // principals triggers the eviction sweep, because only full (idle) buckets
  // are behaviorally identical to never-created ones and thus prunable.
  CppMcpServer::RateLimitConfig prune_config;
  prune_config.enabled = true;
  prune_config.scope = CppMcpServer::RateLimitScope::Principal;
  prune_config.default_rule.enabled = true;
  prune_config.default_rule.capacity = 1;
  prune_config.default_rule.refill_per_second = 0.0;
  CppMcpServer::RateLimiter prune_limiter(prune_config);
  CppMcpServer::RateLimitRequest throttled;
  throttled.principal = "throttled-principal";
  throttled.method = "tools/call";
  check(prune_limiter.checkAndConsume(throttled).allowed,
        "first request for the throttled principal should be allowed");
  check(!prune_limiter.checkAndConsume(throttled).allowed,
        "throttled principal should be denied after spending capacity");
  // Drive well past the prune watermark (4096) with distinct principals. Each
  // is allowed once, leaving a full bucket that the sweep should reclaim.
  for (int i = 0; i < 6000; ++i) {
    CppMcpServer::RateLimitRequest flood;
    flood.principal = "flood-" + std::to_string(i);
    flood.method = "tools/call";
    (void)prune_limiter.checkAndConsume(flood);
  }
  check(!prune_limiter.checkAndConsume(throttled).allowed,
        "in-debt bucket must survive the eviction sweep and keep denying");

  auto blocking_transport = std::make_shared<BlockingSelftestTransport>();
  CppMcpServer::ServerCreateInfo blocking_info;
  blocking_info.implementation.name = "blocking-selftest";
  blocking_info.implementation.version = "1.0";
  blocking_info.transportKind = CppMcp::TransportKind::Custom;
  blocking_info.customTransport = blocking_transport;
  CppMcpServer::MCPServer blocking_server(std::move(blocking_info));
  std::thread server_thread([&blocking_server] { blocking_server.start(); });
  check(blocking_transport->waitUntilStarted(),
        "server start should enter the transport loop");
  std::thread first_stop([&blocking_server] { blocking_server.stop(); });
  std::thread second_stop([&blocking_server] { blocking_server.stop(); });
  first_stop.join();
  second_stop.join();
  server_thread.join();
  bool restart_rejected = false;
  try {
    blocking_server.start();
  } catch (const std::logic_error &) {
    restart_rejected = true;
  }
  check(restart_rejected, "server should reject restart after terminal stop");

  auto throwing_stop_transport =
      std::make_shared<ThrowingStopSelftestTransport>();
  CppMcpServer::ServerCreateInfo throwing_stop_info;
  throwing_stop_info.implementation.name = "throwing-stop-selftest";
  throwing_stop_info.implementation.version = "1.0";
  throwing_stop_info.transportKind = CppMcp::TransportKind::Custom;
  throwing_stop_info.customTransport = throwing_stop_transport;
  CppMcpServer::MCPServer throwing_stop_server(std::move(throwing_stop_info));
  bool stop_failure_reported = false;
  try {
    throwing_stop_server.stop();
  } catch (const std::runtime_error &) {
    stop_failure_reported = true;
  }
  check(stop_failure_reported,
        "explicit server stop should report custom transport failures");
  throwing_stop_server.stop();

  auto retained_transport = std::make_shared<SelftestTransport>();
  {
    CppMcpServer::ServerCreateInfo retained_info;
    retained_info.implementation.name = "retained-transport";
    retained_info.implementation.version = "1.0";
    retained_info.transportKind = CppMcp::TransportKind::Custom;
    retained_info.customTransport = retained_transport;
    CppMcpServer::MCPServer retained_server(std::move(retained_info));
  }
  check(!retained_transport->dispatch(discover).has_value(),
        "custom transport should be unbound after server destruction");

  auto shared_tool = std::make_shared<SelftestTool>("shared_tool");
  auto shared_handler = std::make_shared<SelftestMethodHandler>();
  auto second_transport = std::make_shared<SelftestTransport>();
  CppMcpServer::ServerCreateInfo second_info;
  second_info.implementation.name = "second-selftest";
  second_info.implementation.version = "1.0";
  second_info.transportKind = CppMcp::TransportKind::Custom;
  second_info.customTransport = second_transport;
  CppMcpServer::MCPServer second_server(std::move(second_info));
  check(empty_server.registerObject(shared_tool),
        "first server should accept a shared tool");
  check(!second_server.registerObject(shared_tool),
        "second server should reject an already-bound tool");
  check(empty_server.registerMethodHandler(shared_handler),
        "first server should accept a custom handler");
  check(!second_server.registerMethodHandler(shared_handler),
        "second server should reject an already-bound handler");

  const auto dispatchMalformedExtension =
      [transport](const std::string &method) -> std::optional<jsoncons::json> {
    jsoncons::json request(jsoncons::json_object_arg);
    request[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
    request[CppMcp::kKeyId] = method;
    request[CppMcp::kKeyMethod] = method;
    request[CppMcp::kKeyParams][CppMcp::kKeyMeta]
           [CppMcp::kMetaProtocolVersion] = CppMcp::kDefaultMcpProtocolVersion;
    request[CppMcp::kKeyParams][CppMcp::kKeyMeta]
           [CppMcp::kMetaClientCapabilities] = jsoncons::json::object();
    return transport->dispatch(request);
  };
  for (const std::string &method :
       {"selftest/malformed", "selftest/malformed-meta",
        "selftest/malformed-result-type"}) {
    const std::optional<jsoncons::json> normalized =
        dispatchMalformedExtension(method);
    check(normalized.has_value() &&
              normalized->get_value_or<std::string>(CppMcp::kKeyId,
                                                    std::string()) == method &&
              normalized->contains(CppMcp::kKeyError),
          "invalid serialized custom handler results should become errors");
  }

  auto invalidServerRejected = [](CppMcpServer::ServerCreateInfo info) {
    try {
      CppMcpServer::MCPServer server(std::move(info));
      return false;
    } catch (const std::invalid_argument &) {
      return true;
    }
  };
  CppMcpServer::ServerCreateInfo missing_identity;
  missing_identity.implementation.version = "1";
  check(invalidServerRejected(std::move(missing_identity)),
        "server should reject missing required identity");
  CppMcpServer::ServerCreateInfo missing_custom;
  missing_custom.implementation.name = "invalid-custom";
  missing_custom.implementation.version = "1";
  missing_custom.transportKind = CppMcp::TransportKind::Custom;
  check(invalidServerRejected(std::move(missing_custom)),
        "custom transport selection should require an instance");
  CppMcpServer::ServerCreateInfo invalid_port;
  invalid_port.implementation.name = "invalid-port";
  invalid_port.implementation.version = "1";
  invalid_port.transportKind = CppMcp::TransportKind::StreamableHttp;
  invalid_port.port = 70000;
  check(invalidServerRejected(std::move(invalid_port)),
        "HTTP transport should reject an invalid port");
  CppMcpServer::ServerCreateInfo invalid_website;
  invalid_website.implementation.name = "invalid-website";
  invalid_website.implementation.version = "1";
  invalid_website.implementation.websiteUrl = "not a URI";
  check(invalidServerRejected(std::move(invalid_website)),
        "server should reject an invalid website URI");
  CppMcpServer::ServerCreateInfo invalid_icon;
  invalid_icon.implementation.name = "invalid-icon";
  invalid_icon.implementation.version = "1";
  invalid_icon.implementation.icons.push_back(
      CppMcp::Icon{"not a URI", std::nullopt, {}, std::nullopt});
  check(invalidServerRejected(std::move(invalid_icon)),
        "server should reject an invalid icon URI");

  const std::string large_payload(8192, '\xA5');
  const std::string large_encoded = CppMcp::base64Encode(large_payload);
  std::string large_decoded;
  check(CppMcp::base64Decode(large_encoded, large_decoded) &&
            large_decoded == large_payload,
        "standard Base64 should round-trip long binary payloads");
  check(!CppMcp::base64Decode("AB==", large_decoded),
        "standard Base64 should reject non-canonical padding bits");
  check(CppMcpServer::OAuth::metadataUrlForResource(
            "https://resource.example/mcp?tenant=one") ==
            "https://resource.example/.well-known/oauth-protected-resource/mcp",
        "OAuth metadata URL should exclude resource query components");
  check(CppMcpServer::OAuth::metadataUrlForResource(
            "https://resource.example?tenant=one") ==
            "https://resource.example/.well-known/oauth-protected-resource",
        "OAuth root metadata URL should exclude resource query components");

  auto oauthConfig = [] {
    CppMcpServer::OAuth::OAuthConfig config;
    config.resource = "https://resource.example/mcp";
    config.authorization_servers = {"https://auth.example"};
    config.issuers = {"https://auth.example"};
    CppMcpServer::OAuth::OAuthStaticKey key;
    key.kid = "key-1";
    key.key = "0123456789abcdef0123456789abcdef";
    key.algorithm = "HS256";
    key.key_type = CppMcpServer::OAuth::OAuthKeyType::Symmetric;
    config.static_keys.push_back(key);
    return config;
  };
  auto oauthRejected = [](CppMcpServer::OAuth::OAuthConfig config) {
    try {
      CppMcpServer::ServerCreateInfo info;
      info.implementation.name = "oauth-selftest";
      info.implementation.version = "1.0";
      info.transportKind = CppMcp::TransportKind::Custom;
      info.customTransport = std::make_shared<SelftestTransport>();
      info.oauth = std::move(config);
      CppMcpServer::MCPServer server(std::move(info));
      return false;
    } catch (const std::invalid_argument &) {
      return true;
    }
  };

  CppMcpServer::OAuth::OAuthConfig duplicate_keys = oauthConfig();
  duplicate_keys.static_keys.push_back(duplicate_keys.static_keys.front());
  check(oauthRejected(std::move(duplicate_keys)),
        "OAuth should reject duplicate static key ids");

  CppMcpServer::OAuth::OAuthConfig short_hmac = oauthConfig();
  short_hmac.static_keys.front().key = "too-short";
  check(oauthRejected(std::move(short_hmac)),
        "OAuth should reject short HMAC verification keys");
  CppMcpServer::OAuth::OAuthConfig missing_servers = oauthConfig();
  missing_servers.authorization_servers.clear();
  check(oauthRejected(std::move(missing_servers)),
        "OAuth should require an authorization server");
  CppMcpServer::OAuth::OAuthConfig insecure_server = oauthConfig();
  insecure_server.authorization_servers = {"http://auth.example"};
  check(oauthRejected(std::move(insecure_server)),
        "OAuth should reject non-HTTPS authorization servers");
  CppMcpServer::OAuth::OAuthConfig unsupported_algorithm = oauthConfig();
  unsupported_algorithm.allowed_algorithms = {"none"};
  check(oauthRejected(std::move(unsupported_algorithm)),
        "OAuth should reject unsupported allowed algorithms");
  CppMcpServer::OAuth::OAuthConfig unpinned_static_key = oauthConfig();
  unpinned_static_key.static_keys.front().algorithm.clear();
  check(oauthRejected(std::move(unpinned_static_key)),
        "OAuth should require an algorithm on static keys");

  CppMcpServer::OAuth::OAuthConfig untrusted_jwks = oauthConfig();
  untrusted_jwks.static_keys.clear();
  untrusted_jwks.jwks_uri = "https://keys.attacker.invalid/jwks";
  check(oauthRejected(std::move(untrusted_jwks)),
        "OAuth should reject a JWKS host outside issuer configuration");

  if (failures == 0) {
    std::cout << "selftest OK\n";
  }
  return failures == 0 ? 0 : 1;
}

}  // namespace

int runServerSelfTests() {
  const int selftest = runSelftest();
  return selftest == 0 ? runServerHelperTests() : selftest;
}
