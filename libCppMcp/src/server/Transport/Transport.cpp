// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Transport/Transport.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/ThreadPool.h"
#include "private/server/ServerRuntime.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"
#include "server/RateLimiter.h"
#include "server/Rpc/CompletionProvider.h"

#include <cassert>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace CppMcpServer {

namespace {

std::string extractRateLimitObjectKey(const jsoncons::json &request) {
  if (!request.is_object()) {
    return {};
  }
  const std::string method =
      request.get_value_or<std::string>(CppMcp::kKeyMethod, std::string());
  const jsoncons::json *params =
      CppMcp::findMember(request, CppMcp::kKeyParams);
  if (params == nullptr || !params->is_object()) {
    return {};
  }

  if (method == CppMcp::toString(CppMcp::MethodNames::ToolsCall) ||
      method == CppMcp::toString(CppMcp::MethodNames::PromptsGet)) {
    return params->get_value_or<std::string>("name", std::string());
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::ResourcesRead)) {
    return params->get_value_or<std::string>("uri", std::string());
  }
  if (method != CppMcp::toString(CppMcp::MethodNames::CompletionComplete)) {
    return {};
  }

  const jsoncons::json *reference = CppMcp::findMember(*params, "ref");
  if (reference == nullptr || !reference->is_object()) {
    return {};
  }
  const std::optional<CppMcp::CompletionRefKind> kind =
      CppMcp::parseCompletionRefKind(
          reference->get_value_or<std::string>("type", std::string()));
  if (!kind.has_value()) {
    return {};
  }
  const char *key = *kind == CppMcp::CompletionRefKind::Prompt ? "name" : "uri";
  return CompletionProvider::objectKey(
      *kind, reference->get_value_or<std::string>(key, std::string()));
}

jsoncons::json makeRateLimitErrorResponse(const jsoncons::json &id,
                                          const RateLimitDecision &decision) {
  jsoncons::json response = McpWireProtocol::makeServerErrorResponse(
      id, decision.message.empty() ? "Rate limit exceeded" : decision.message);
  response[CppMcp::kKeyError][CppMcp::kKeyData]["retryAfterMs"] =
      decision.retry_after_ms;
  return response;
}

}  // namespace

class Transport::Impl {
 public:
  explicit Impl(Transport *owner) : self_(owner), request_pool_(16) {
    assert(self_ != nullptr);
  }

  void runRequestThread(const std::string &request_jsonObj);

  void bind(Binding binding);
  void unbind();
  std::optional<std::string> protectedResourceMetadataJsonObj() const;
  std::string resourceMetadataUrl() const;
  MessageHandler messageHandler() const;
  bool hasAuthenticationCallback() const;
  bool hasAuthorizationCallback() const;
  CppMcpServer::AuthenticationResult authenticate(
      const CppMcpServer::AuthContext &context) const;
  CppMcpServer::AuthorizationResult authorize(
      const CppMcpServer::AuthContext &context,
      const CppMcpServer::AuthenticationResult &authentication) const;
  ServerRuntime *serverRuntime() const;
  std::string protectedResourceMetadataPath() const;
  Transport::AdmitOutcome admitRequest(
      const std::string &transport_name, std::string_view request_jsonObj,
      const std::function<CppMcpServer::AuthContext(std::string_view)>
          &make_auth_context) const;
  bool checkRateLimitAdmission(
      const std::string &transport_name, const std::string &item_jsonObj,
      std::optional<std::string> &denial_response_jsonObj) const;
  bool executeRequestAsync(std::string request_jsonObj);
  bool ownsCurrentRequestWorker() const;
  void shutdownAndWait();

 private:
  Transport *self_ = nullptr;
  MessageHandler message_handler_;
  CppMcpServer::CustomAuthenticationCallback authentication_callback_;
  CppMcpServer::CustomAuthorizationCallback authorization_callback_;
  ServerRuntime *server_runtime_ = nullptr;
  mutable std::mutex auth_mutex_;
  std::optional<std::string> protected_resource_metadata_jsonObj_;
  std::string resource_metadata_url_;
  CppMcp::ThreadPool request_pool_;
};

Transport::Transport() : impl_(std::make_unique<Impl>(this)) {}

Transport::~Transport() = default;

void Transport::handleNoResponse(std::string_view request_jsonObj) {
  (void)request_jsonObj;
}

void Transport::closeStream(std::string_view stream_key) { (void)stream_key; }

void Transport::stop() {
  if (impl_->ownsCurrentRequestWorker()) {
    throw std::logic_error(
        "Transport::stop() cannot be called from a request worker");
  }
  std::exception_ptr stop_failure;
  try {
    requestStop();
  } catch (...) {
    stop_failure = std::current_exception();
  }
  shutdownAndWait();
  if (stop_failure) {
    std::rethrow_exception(stop_failure);
  }
}

void Transport::requestStop() {}

void Transport::bind(Binding binding) { impl_->bind(std::move(binding)); }

void Transport::unbind() { impl_->unbind(); }

void Transport::Impl::bind(Binding binding) {
  assert(binding.serverRuntime != nullptr);
  std::lock_guard<std::mutex> lock(auth_mutex_);
  message_handler_ = std::move(binding.messageHandler);
  authentication_callback_ = std::move(binding.authentication);
  authorization_callback_ = std::move(binding.authorization);
  server_runtime_ = binding.serverRuntime;
  protected_resource_metadata_jsonObj_ =
      std::move(binding.protectedResourceMetadata_jsonObj);
  resource_metadata_url_ = std::move(binding.resourceMetadataUrl);
}

void Transport::Impl::unbind() {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  message_handler_ = {};
  authentication_callback_ = {};
  authorization_callback_ = {};
  server_runtime_ = nullptr;
  protected_resource_metadata_jsonObj_.reset();
  resource_metadata_url_.clear();
}

std::optional<std::string> Transport::protectedResourceMetadataJsonObj() const {
  return impl_->protectedResourceMetadataJsonObj();
}

std::optional<std::string> Transport::Impl::protectedResourceMetadataJsonObj()
    const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return protected_resource_metadata_jsonObj_;
}

std::string Transport::Impl::resourceMetadataUrl() const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return resource_metadata_url_;
}

std::string Transport::protectedResourceMetadataPath() const {
  return impl_->protectedResourceMetadataPath();
}

std::string Transport::Impl::protectedResourceMetadataPath() const {
  const std::string url = resourceMetadataUrl();
  if (url.empty()) {
    return std::string();
  }
  // Extract the path component from scheme://authority<path>. Absent path
  // means the metadata is served at the origin root.
  const std::string::size_type scheme = url.find("://");
  const std::string::size_type authority_start =
      scheme == std::string::npos ? 0 : scheme + 3;
  std::string::size_type path_start = url.find('/', authority_start);
  if (path_start == std::string::npos) {
    return std::string();
  }
  std::string path = url.substr(path_start);
  const std::string::size_type q = path.find_first_of("?#");
  if (q != std::string::npos) {
    path.resize(q);
  }
  return path;
}

Transport::MessageHandler Transport::messageHandler() const {
  return impl_->messageHandler();
}

Transport::MessageHandler Transport::Impl::messageHandler() const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return message_handler_;
}

bool Transport::hasAuthenticationCallback() const {
  return impl_->hasAuthenticationCallback();
}

bool Transport::Impl::hasAuthenticationCallback() const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return static_cast<bool>(authentication_callback_);
}

bool Transport::hasAuthorizationCallback() const {
  return impl_->hasAuthorizationCallback();
}

bool Transport::Impl::hasAuthorizationCallback() const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return static_cast<bool>(authorization_callback_);
}

CppMcpServer::AuthenticationResult Transport::authenticate(
    const CppMcpServer::AuthContext &context) const {
  return impl_->authenticate(context);
}

CppMcpServer::AuthenticationResult Transport::Impl::authenticate(
    const CppMcpServer::AuthContext &context) const {
  CppMcpServer::CustomAuthenticationCallback callback;
  {
    std::lock_guard<std::mutex> lock(auth_mutex_);
    callback = authentication_callback_;
  }
  return callback ? callback(context)
                  : CppMcpServer::AuthenticationResult::allow();
}

CppMcpServer::AuthorizationResult Transport::authorize(
    const CppMcpServer::AuthContext &context,
    const CppMcpServer::AuthenticationResult &authentication) const {
  return impl_->authorize(context, authentication);
}

CppMcpServer::AuthorizationResult Transport::Impl::authorize(
    const CppMcpServer::AuthContext &context,
    const CppMcpServer::AuthenticationResult &authentication) const {
  CppMcpServer::CustomAuthorizationCallback callback;
  {
    std::lock_guard<std::mutex> lock(auth_mutex_);
    callback = authorization_callback_;
  }
  return callback ? callback(context, authentication)
                  : CppMcpServer::AuthorizationResult::allow();
}

ServerRuntime *Transport::serverRuntime() const {
  return impl_->serverRuntime();
}

ServerRuntime *Transport::Impl::serverRuntime() const {
  std::lock_guard<std::mutex> lock(auth_mutex_);
  return server_runtime_;
}

bool Transport::checkRateLimitAdmission(
    const std::string &transport_name, const std::string &item_jsonObj,
    std::optional<std::string> &denial_response_jsonObj) const {
  return impl_->checkRateLimitAdmission(transport_name, item_jsonObj,
                                        denial_response_jsonObj);
}

bool Transport::Impl::checkRateLimitAdmission(
    const std::string &transport_name, const std::string &item_jsonObj,
    std::optional<std::string> &denial_response_jsonObj) const {
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonObjToJson(item_jsonObj);
  if (!parsed.has_value()) {
    return false;
  }
  const jsoncons::json &wire_item = *parsed;
  ServerRuntime *runtime = serverRuntime();
  if (runtime == nullptr) {
    return false;
  }
  RateLimitRequest request;
  request.transport = transport_name;
  if (wire_item.is_object()) {
    request.method =
        wire_item.get_value_or<std::string>(CppMcp::kKeyMethod, std::string());
    request.extra_key = extractRateLimitObjectKey(wire_item);
    request.is_notification = wire_item.contains(CppMcp::kKeyMethod) &&
                              !wire_item.contains(CppMcp::kKeyId);
    const jsoncons::json params =
        CppMcp::getMemberOr(wire_item, CppMcp::kKeyParams, nullptr);
    if (params.is_object()) {
      const jsoncons::json meta =
          CppMcp::getMemberOr(params, CppMcp::kKeyMeta, nullptr);
      if (meta.is_object() && meta.contains(CppMcp::kMetaPrincipal) &&
          meta[CppMcp::kMetaPrincipal].is_string()) {
        request.principal = meta[CppMcp::kMetaPrincipal].as<std::string>();
      }
    }
  }
  if (request.method ==
      CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled)) {
    return true;
  }

  RateLimiter &limiter = runtime->rateLimiter();

  const RateLimitDecision decision = limiter.checkAndConsume(request);
  if (decision.allowed) {
    return true;
  }

  if (wire_item.is_object() && CppMcp::isJsonRpcId(CppMcp::getMemberOr(
                                   wire_item, CppMcp::kKeyId, nullptr))) {
    denial_response_jsonObj = CppMcp::jsonObjFromJson(
        makeRateLimitErrorResponse(wire_item[CppMcp::kKeyId], decision));
  }
  return false;
}

bool Transport::executeRequestAsync(std::string request_jsonObj) {
  return impl_->executeRequestAsync(std::move(request_jsonObj));
}

bool Transport::ownsCurrentRequestWorker() const {
  return impl_->ownsCurrentRequestWorker();
}

bool Transport::Impl::executeRequestAsync(std::string request_jsonObj) {
  return request_pool_.submit(std::bind(&Transport::Impl::runRequestThread,
                                        this, std::move(request_jsonObj)));
}

bool Transport::Impl::ownsCurrentRequestWorker() const {
  return request_pool_.ownsCurrentThread();
}

Transport::AdmitOutcome Transport::admitRequest(
    const std::string &transport_name, std::string_view request_jsonObj,
    const std::function<CppMcpServer::AuthContext(std::string_view)>
        &make_auth_context) const {
  return impl_->admitRequest(transport_name, request_jsonObj,
                             make_auth_context);
}

Transport::AdmitOutcome Transport::Impl::admitRequest(
    const std::string &transport_name, std::string_view request_jsonObj,
    const std::function<CppMcpServer::AuthContext(std::string_view)>
        &make_auth_context) const {
  AdmitOutcome outcome;
  const std::optional<jsoncons::json> parsed =
      CppMcp::parseJson(std::string(request_jsonObj));
  if (!parsed.has_value()) {
    outcome.wants_response = true;
    outcome.denial_jsonObj =
        CppMcp::dumpCompact(McpWireProtocol::makeParseErrorResponse());
    return outcome;
  }
  if (!parsed->is_object()) {
    outcome.wants_response = true;
    outcome.denial_jsonObj =
        CppMcp::dumpCompact(McpWireProtocol::makeInvalidRequestResponse(
            nullptr, "Invalid Request: expected a single JSON-RPC object"));
    return outcome;
  }
  const jsoncons::json &wire_request = *parsed;

  // 1. Authenticate (against the pre-stamp body).
  CppMcpServer::AuthenticationResult authentication =
      CppMcpServer::AuthenticationResult::allow();
  if (hasAuthenticationCallback()) {
    authentication = authenticate(make_auth_context(request_jsonObj));
    if (!authentication.authenticated) {
      outcome.action = AdmitAction::Reject;
      outcome.denial_is_auth = true;
      outcome.http_status =
          authentication.http_status > 0 ? authentication.http_status : 401;
      outcome.message = authentication.message;
      outcome.www_authenticate = authentication.www_authenticate;
      if (wire_request.is_object() &&
          CppMcp::isJsonRpcId(
              CppMcp::getMemberOr(wire_request, CppMcp::kKeyId, nullptr))) {
        outcome.denial_jsonObj =
            CppMcp::dumpCompact(McpWireProtocol::makeServerErrorResponse(
                wire_request[CppMcp::kKeyId], authentication.message));
      }
      return outcome;
    }
  }

  // 2. Stamp the authenticated principal + scopes (server-internal `_meta`),
  // overwriting any client-supplied values so they cannot be spoofed.
  jsoncons::json req = McpWireProtocol::stampAuthContext(
      wire_request, authentication.principal, authentication.granted_scopes);
  outcome.stream_key = McpWireProtocol::jsonRpcIdKeyOrEmpty(req);

  // 3. Preflight the JSON-RPC shape.
  const auto preflight = McpWireProtocol::preflightIncomingJsonRpcMessage(req);
  outcome.wants_response = preflight.wants_response;
  if (preflight.action ==
      McpWireProtocol::IncomingJsonRpcAction::DropNoResponse) {
    outcome.action = AdmitAction::Reject;
    return outcome;
  }
  if (preflight.action ==
      McpWireProtocol::IncomingJsonRpcAction::RejectWithError) {
    outcome.action = AdmitAction::Reject;
    outcome.denial_jsonObj = CppMcp::dumpCompact(preflight.error_response);
    return outcome;
  }

  // 4. Authorize (against the stamped body).
  if (hasAuthorizationCallback()) {
    const std::string stamped_request = CppMcp::dumpCompact(req);
    const CppMcpServer::AuthorizationResult authz =
        authorize(make_auth_context(stamped_request), authentication);
    if (!authz.authorized) {
      outcome.action = AdmitAction::Reject;
      outcome.denial_is_auth = true;
      outcome.http_status = authz.http_status > 0 ? authz.http_status : 403;
      outcome.message = authz.message;
      outcome.www_authenticate = authz.www_authenticate;
      if (preflight.wants_response) {
        jsoncons::json denial = McpWireProtocol::makeServerErrorResponse(
            CppMcp::getMemberOr(req, CppMcp::kKeyId, nullptr), authz.message);
        if (authz.data_jsonval.has_value()) {
          const std::optional<jsoncons::json> parsed_data =
              CppMcp::jsonValToJson(*authz.data_jsonval);
          if (!parsed_data.has_value()) {
            denial = McpWireProtocol::makeServerErrorResponse(
                CppMcp::getMemberOr(req, CppMcp::kKeyId, nullptr),
                "Authorization callback returned malformed error data");
            outcome.http_status = 500;
            outcome.message =
                "Authorization callback returned malformed error data";
            outcome.denial_jsonObj = CppMcp::dumpCompact(denial);
            return outcome;
          }
          denial[CppMcp::kKeyError][CppMcp::kKeyData] = *parsed_data;
        }
        outcome.denial_jsonObj = CppMcp::dumpCompact(denial);
      }
      return outcome;
    }
  }

  // 5. Rate limit.
  std::optional<std::string> denial_response_jsonObj;
  if (!checkRateLimitAdmission(transport_name, CppMcp::jsonObjFromJson(req),
                               denial_response_jsonObj)) {
    outcome.action = AdmitAction::Reject;
    if (preflight.wants_response && denial_response_jsonObj.has_value()) {
      outcome.denial_jsonObj = *denial_response_jsonObj;
    }
    return outcome;
  }

  outcome.action =
      preflight.action ==
              McpWireProtocol::IncomingJsonRpcAction::DispatchNoResponse
          ? AdmitAction::DispatchNoResponse
          : AdmitAction::DispatchExpectResponse;
  outcome.request_jsonObj = CppMcp::dumpCompact(req);
  return outcome;
}

void Transport::shutdownAndWait() { impl_->shutdownAndWait(); }

void Transport::Impl::shutdownAndWait() { request_pool_.join(); }

void Transport::Impl::runRequestThread(const std::string &request_jsonObj) {
  const MessageHandler handler = messageHandler();
  if (!handler) {
    return;
  }

  const std::optional<jsoncons::json> parsed =
      CppMcp::parseJson(request_jsonObj);
  const jsoncons::json wire_request =
      parsed.has_value() ? *parsed : jsoncons::json(nullptr);

  // The inline response stream is keyed by the request id (stateless model:
  // there is no session id). Notifications/no-id messages have an empty key.
  const std::string stream_key =
      wire_request.is_object()
          ? McpWireProtocol::jsonRpcIdKeyOrEmpty(wire_request)
          : std::string();

  try {
    std::optional<std::string> response_jsonObj = handler(request_jsonObj);
    if (response_jsonObj.has_value()) {
      (void)self_->sendMessage(stream_key, *response_jsonObj);
    } else {
      self_->handleNoResponse(request_jsonObj);
    }
  } catch (const std::exception &) {
    if (!wire_request.is_object() ||
        !CppMcp::isJsonRpcId(
            CppMcp::getMemberOr(wire_request, CppMcp::kKeyId, nullptr))) {
      return;  // Notifications and malformed no-id messages must not receive
               // exception responses.
    }
    const jsoncons::json resp = McpWireProtocol::makeInternalErrorResponse(
        wire_request[CppMcp::kKeyId], "Request processing failed");
    (void)self_->sendMessage(stream_key, CppMcp::dumpCompact(resp));
  } catch (...) {
    if (!wire_request.is_object() ||
        !CppMcp::isJsonRpcId(
            CppMcp::getMemberOr(wire_request, CppMcp::kKeyId, nullptr))) {
      return;  // Notifications and malformed no-id messages must not receive
               // exception responses.
    }
    const jsoncons::json resp = McpWireProtocol::makeInternalErrorResponse(
        wire_request[CppMcp::kKeyId], "Request processing failed");
    (void)self_->sendMessage(stream_key, CppMcp::dumpCompact(resp));
  }
}

}  // namespace CppMcpServer
