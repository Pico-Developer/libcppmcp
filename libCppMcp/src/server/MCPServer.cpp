// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/MCPServer.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"
#include "private/server/Handler/CompletionHandler.h"
#include "private/server/Handler/DiscoverHandler.h"
#include "private/server/Handler/NotificationsHandler.h"
#include "private/server/Handler/PromptsHandler.h"
#include "private/server/Handler/ResourcesHandler.h"
#include "private/server/Handler/SubscriptionsHandler.h"
#include "private/server/Handler/ToolsHandler.h"
#include "private/server/Handler/WireMethodHandler.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Logger.h"
#include "private/server/ProgressRegistry.h"
#include "private/server/Rpc/MCPJsonValidation.h"
#include "private/server/ServerRuntime.h"
#include "private/server/Transport/AuthHelper.h"
#include "private/server/Transport/McpWireProtocol.h"
#include "private/server/Transport/PocoTransport.h"
#include "private/server/Transport/StdioTransport.h"

#include "server/Handler/RequestContext.h"
#include "server/RateLimiter.h"
#include "server/Rpc/CompletionProvider.h"
#include "server/Rpc/Prompt.h"
#include "server/Rpc/Resource.h"
#include "server/Rpc/ResourceProvider.h"
#include "server/Rpc/ResourceTemplate.h"
#include "server/Rpc/RpcBase.h"
#include "server/Rpc/Tool.h"

#include <cassert>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace CppMcpServer {

class MCPServer::Impl final : public ServerRuntime {
 public:
  explicit Impl(MCPServer *owner) : self_(owner) {}
  ~Impl() override;

  void init(MCPServer *owner, ServerCreateInfo info);
  void start();
  void stop();
  void registerBuiltinMethodHandlers();
  void registerMethodHandlerInternal(
      const std::shared_ptr<WireMethodHandler> &handler);
  bool registerMethodHandler(const std::shared_ptr<MethodHandler> &handler);
  bool registerObject(const std::shared_ptr<RpcBase> &object);
  bool unregisterObject(const std::shared_ptr<RpcBase> &object);
  bool hasTools() const;
  std::vector<CppMcp::McpHeaderParamSpec> toolHeaderSpecs(
      const std::string &tool_name) const override;
  const std::string &getServerName() const;
  const std::string &getServerVersion() const;
  std::string getServerInstructions() const;
  const CppMcp::Implementation &getServerInfo() const;
  const jsoncons::json &getServerInfoJson() const;
  jsoncons::json buildServerCapabilities() const;
  bool registerExperimentalCapability(const std::string &key,
                                      std::string value_jsonObj);
  bool unregisterExperimentalCapability(const std::string &key);
  std::map<std::string, std::string> experimentalCapabilitiesJsonObj() const;
  jsoncons::json experimentalCapabilitiesJson() const;
  RateLimiter &rateLimiter() override;
  const RateLimiter &rateLimiter() const;

  CppMcpServer::AuthenticationResult authenticate(
      const CppMcpServer::AuthContext &context);
  CppMcpServer::AuthorizationResult authorize(
      const CppMcpServer::AuthContext &context,
      const CppMcpServer::AuthenticationResult &authentication) const;

  std::optional<jsoncons::json> handleRequest(const jsoncons::json &request);
  std::optional<std::string> handleSerializedRequest(std::string_view request);
  // Parses the per-request `_meta` capability envelope into `ctx` and, for
  // non-notification requests, validates the required fields (SEP-2575). On
  // failure returns the JSON-RPC error to send; on success returns nullopt.
  std::optional<jsoncons::json> parseAndValidateMeta(
      const jsoncons::json &request, bool is_notification,
      WireRequestContext &ctx);
  // Routes a validated request to its registered handler and finalizes
  // the JSON-RPC response envelope.
  jsoncons::json dispatchRequest(const jsoncons::json &request,
                                 const WireRequestContext &ctx);

  void onNotificationCancelCall(const jsoncons::json &request_id);
  void onStreamClosed(const std::string &stream_key) override;

  bool sendNotification(const std::string &stream_key,
                        const std::string &method,
                        const jsoncons::json &params);
  void closeSubscriptionStream(const std::string &stream_key,
                               const jsoncons::json &response);
  void broadcastNotification(const std::string &capability_key,
                             const std::string &method,
                             const jsoncons::json &params);
  bool notifyResourceUpdated(const std::string &uri);
  bool notifyTaskUpdated(const std::string &task_id,
                         const std::string &principal_key,
                         const jsoncons::json &task);
  bool sendProgressNotification(const std::string &stream_key,
                                const jsoncons::json &progressToken,
                                double progress, double total,
                                const std::string &message);
  bool sendLogMessage(const RequestContext &ctx, CppMcp::LogLevel level,
                      const std::string &logger, const jsoncons::json &data);

 private:
  enum class LifecycleState : std::uint8_t {
    Ready,
    Running,
    Stopping,
    Stopped,
  };

  // Copies the currently-registered handlers (each deduplicated by identity)
  // under method_handlers_mutex_ so callers can invoke them without holding the
  // lock. Shared by the cancel and stream-closed fan-out paths.
  void snapshotHandlers(
      std::vector<std::shared_ptr<WireMethodHandler>> &wire_handlers,
      std::vector<std::shared_ptr<MethodHandler>> &extension_handlers);

  MCPServer *self_ = nullptr;
  std::mutex lifecycle_mutex_;
  std::condition_variable lifecycle_cv_;
  LifecycleState lifecycle_state_ = LifecycleState::Ready;

  CppMcp::Implementation server_info_;
  jsoncons::json server_info_json_ = jsoncons::json::object();
  // Discovery metadata is set once during init() and never mutated afterward,
  // so it needs no lock.
  std::string server_instructions_;
  // Experimental capabilities may be registered/unregistered at runtime.
  mutable std::mutex experimental_mutex_;
  std::map<std::string, std::string> experimental_capabilities_jsonObj_;
  jsoncons::json experimental_capabilities_json_ = jsoncons::json::object();
  std::shared_ptr<Transport> transport_;
  AuthHelper auth_helper_;
  RateLimiter rate_limiter_;

  // Built-in parsed-wire handlers and public extension handlers are separate
  // so internal protocol code never leaks its JSON DOM boundary to embedders.
  std::map<std::string, std::shared_ptr<WireMethodHandler>>
      wire_method_handlers_;
  std::map<std::string, std::shared_ptr<MethodHandler>>
      extension_method_handlers_;
  std::mutex method_handlers_mutex_;

  // Internal protocol-plumbing handlers.
  std::shared_ptr<DiscoverHandler> discover_handler_;
  std::shared_ptr<NotificationsHandler> notifications_handler_;
  // Public embedder-facing handlers.
  std::shared_ptr<ToolsHandler> tools_handler_;
  std::shared_ptr<ResourcesHandler> resources_handler_;
  std::shared_ptr<PromptsHandler> prompts_handler_;
  std::shared_ptr<CompletionHandler> completion_handler_;

  // Internal subscription-stream router.
  std::shared_ptr<SubscriptionsHandler> subscriptions_handler_;

  // Per-request progress state keyed by request id (the response-stream key).
  // Requests are independent in the stateless model; this lives only for the
  // duration of an in-flight request (and its task, if any).
  ProgressRegistry progress_registry_;
};

static std::shared_ptr<Transport> makeTransport(
    CppMcp::TransportKind kind, int port,
    const std::shared_ptr<Transport> &custom) {
  switch (kind) {
    case CppMcp::TransportKind::Custom:
      if (!custom) {
        throw std::invalid_argument(
            "ServerCreateInfo.customTransport is required for Custom");
      }
      return custom;
    case CppMcp::TransportKind::StreamableHttp:
      if (port < 1 || port > 65535) {
        throw std::invalid_argument(
            "ServerCreateInfo.port must be between 1 and 65535");
      }
      return std::make_shared<PocoTransport>(port);
    case CppMcp::TransportKind::Stdio:
      return std::make_shared<StdioTransport>();
  }
  throw std::invalid_argument("unknown TransportKind");
}

RequestContext makePublicRequestContext(const WireRequestContext &wire) {
  RequestContext context;
  context.method = wire.method;
  context.streamKey = CppMcp::jsonRpcIdToKey(wire.id);
  context.requestId = CppMcp::requestIdFromJson(wire.id);
  if (!wire.progress_token.is_null()) {
    context.progressToken = CppMcp::progressTokenFromJson(wire.progress_token);
  }
  context.protocolVersion = wire.protocol_version;
  if (wire.client_info.is_object()) {
    context.clientInfo = CppMcp::implementationFromJson(wire.client_info);
  }
  context.clientCapabilities = wire.client_capabilities;
  if (wire.log_level.has_value()) {
    context.logLevel = CppMcp::parseLogLevel(*wire.log_level);
  }
  context.additionalMeta_jsonval = wire.additional_meta_jsonval;
  context.principal = wire.principal;
  context.grantedScopes = wire.granted_scopes;
  return context;
}

std::string extensionParamsJsonObj(const jsoncons::json &request) {
  jsoncons::json params(jsoncons::json_object_arg);
  if (const jsoncons::json *wire_params =
          CppMcp::findMember(request, CppMcp::kKeyParams);
      wire_params != nullptr && wire_params->is_object()) {
    params = *wire_params;
    params.erase(CppMcp::kKeyMeta);
  }
  return CppMcp::jsonObjFromJson(params);
}

bool isValidExtensionResult(const jsoncons::json &result) {
  const jsoncons::json *result_type =
      CppMcp::findMember(result, CppMcp::kKeyResultType);
  if (result_type != nullptr && !result_type->is_string()) {
    return false;
  }
  const jsoncons::json *meta = CppMcp::findMember(result, CppMcp::kKeyMeta);
  if (meta == nullptr) {
    return true;
  }
  if (!meta->is_object()) {
    return false;
  }
  for (const auto &member : meta->object_range()) {
    const std::string &key(member.key());
    if (!CppMcp::isValidMetaKey(key) ||
        CppMcpServer::isReservedMetaPrefix(key)) {
      return false;
    }
  }
  return true;
}

bool applyExtensionResult(const MethodHandler::Result &handler_result,
                          jsoncons::json &response, jsoncons::json &result) {
  if (std::holds_alternative<std::string>(handler_result)) {
    const std::optional<jsoncons::json> converted =
        CppMcp::jsonObjToJson(std::get<std::string>(handler_result));
    if (!converted.has_value() || !isValidExtensionResult(*converted)) {
      McpWireProtocol::setError(
          response, CppMcp::JsonRpcErrorCode::InternalError,
          "Extension handler returned an invalid serialized result");
      return true;
    }
    result = *converted;
    return true;
  }

  const CppMcp::JsonRpcError &error =
      std::get<CppMcp::JsonRpcError>(handler_result);
  response[CppMcp::kKeyError][CppMcp::kKeyCode] = error.code;
  response[CppMcp::kKeyError][CppMcp::kKeyMessage] = error.message;
  if (error.data_jsonval.has_value()) {
    const std::optional<jsoncons::json> data =
        CppMcp::jsonValToJson(*error.data_jsonval);
    if (!data.has_value()) {
      McpWireProtocol::setError(
          response, CppMcp::JsonRpcErrorCode::InternalError,
          "Extension handler returned invalid serialized error data");
      return true;
    }
    response[CppMcp::kKeyError][CppMcp::kKeyData] = *data;
  }
  return true;
}

// ==========================================================================
// MCPServer: Lifecycle
// ==========================================================================

MCPServer::MCPServer(ServerCreateInfo info)
    : impl_(std::make_unique<Impl>(this)) {
  impl_->init(this, std::move(info));
}

MCPServer::~MCPServer() = default;

void MCPServer::start() { impl_->start(); }

void MCPServer::stop() { impl_->stop(); }

MCPServer::Impl::~Impl() {
  try {
    stop();
  } catch (...) {
  }
  if (transport_) {
    transport_->unbind();
  }
  std::set<WireMethodHandler *> unbound_wire;
  for (auto &entry : wire_method_handlers_) {
    if (entry.second && unbound_wire.insert(entry.second.get()).second) {
      (void)entry.second->bindServer(nullptr);
    }
  }
  wire_method_handlers_.clear();
  std::set<MethodHandler *> unbound_extensions;
  for (auto &entry : extension_method_handlers_) {
    if (entry.second && unbound_extensions.insert(entry.second.get()).second) {
      (void)entry.second->bindServer(nullptr);
    }
  }
  extension_method_handlers_.clear();
}

void MCPServer::Impl::init(MCPServer *owner, ServerCreateInfo info) {
  using std::placeholders::_1;
  using std::placeholders::_2;

  assert(owner != nullptr);
  if (info.implementation.name.empty() || info.implementation.version.empty()) {
    throw std::invalid_argument(
        "ServerCreateInfo.implementation name and version are required");
  }
  const std::optional<jsoncons::json> converted_server_info =
      CppMcp::implementationToJson(info.implementation);
  if (!converted_server_info.has_value()) {
    throw std::invalid_argument(
        "ServerCreateInfo.implementation contains invalid metadata");
  }
  self_ = owner;
  server_info_ = std::move(info.implementation);
  server_info_json_ = *converted_server_info;

  // Discovery metadata is fixed at construction (never changes afterward).
  server_instructions_ = std::move(info.instructions);

  transport_ =
      makeTransport(info.transportKind, info.port, info.customTransport);
  assert(transport_ != nullptr);

  // AuthHelper applies built-in OAuth first, then optional custom callbacks
  // for additional application policy.
  if (info.authenticationCallback) {
    auth_helper_.setCustomAuthenticationCallback(
        std::move(info.authenticationCallback));
  }
  if (info.authorizationCallback) {
    auth_helper_.setCustomAuthorizationCallback(
        std::move(info.authorizationCallback));
  }
  if (info.oauth.has_value()) {
    auth_helper_.enableOAuth(*info.oauth);
  }
  Transport::Binding binding;
  const jsoncons::json protected_metadata =
      auth_helper_.protectedResourceMetadata();
  if (protected_metadata.is_object()) {
    binding.protectedResourceMetadata_jsonObj =
        CppMcp::jsonObjFromJson(protected_metadata);
  }
  binding.resourceMetadataUrl = auth_helper_.resourceMetadataUrl();
  binding.messageHandler =
      std::bind(&MCPServer::Impl::handleSerializedRequest, this, _1);
  binding.authentication = std::bind(&MCPServer::Impl::authenticate, this, _1);
  binding.authorization = std::bind(&MCPServer::Impl::authorize, this, _1, _2);
  binding.serverRuntime = this;
  transport_->bind(std::move(binding));

  // Optional initial global rate-limit policy; per-method/per-object rules are
  // added later through rateLimiter().
  if (info.rateLimit.has_value()) {
    rate_limiter_.setConfig(std::move(*info.rateLimit));
  }

  registerBuiltinMethodHandlers();
}

void MCPServer::Impl::start() {
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_ == LifecycleState::Stopped ||
        lifecycle_state_ == LifecycleState::Stopping) {
      throw std::logic_error("MCPServer cannot restart after stop()");
    }
    if (lifecycle_state_ == LifecycleState::Running) {
      throw std::logic_error("MCPServer::start() is already running");
    }
    lifecycle_state_ = LifecycleState::Running;
  }

  try {
    transport_->start();
  } catch (...) {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_ == LifecycleState::Running) {
      lifecycle_state_ = LifecycleState::Ready;
    }
    lifecycle_cv_.notify_all();
    throw;
  }
  stop();
}

void MCPServer::Impl::stop() {
  if (tools_handler_ && tools_handler_->ownsCurrentTaskWorker()) {
    throw std::logic_error(
        "MCPServer::stop() cannot be called from a task worker");
  }
  if (transport_ && transport_->ownsCurrentRequestWorker()) {
    throw std::logic_error(
        "MCPServer::stop() cannot be called from a request worker");
  }
  {
    std::unique_lock<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_ == LifecycleState::Stopped) {
      return;
    }
    if (lifecycle_state_ == LifecycleState::Stopping) {
      lifecycle_cv_.wait(
          lock, [this] { return lifecycle_state_ == LifecycleState::Stopped; });
      return;
    }
    lifecycle_state_ = LifecycleState::Stopping;
  }

  std::exception_ptr first_failure;
  const auto run_cleanup = [&first_failure](const std::function<void()> &step) {
    try {
      step();
    } catch (...) {
      if (!first_failure) {
        first_failure = std::current_exception();
      }
    }
  };
  if (subscriptions_handler_) {
    run_cleanup([this] { subscriptions_handler_->closeAllSubscriptions(); });
  }
  if (transport_) {
    run_cleanup([this] { transport_->stop(); });
    run_cleanup([this] { transport_->shutdownAndWait(); });
  }
  if (tools_handler_) {
    run_cleanup([this] { tools_handler_->shutdown(); });
  }

  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    lifecycle_state_ = LifecycleState::Stopped;
  }
  lifecycle_cv_.notify_all();
  if (first_failure) {
    std::rethrow_exception(first_failure);
  }
}

// ==========================================================================
// MCPServer: handler accessors
// ==========================================================================

// ==========================================================================
// MCPServer: MCP object registration
// ==========================================================================

bool MCPServer::registerObject(const std::shared_ptr<RpcBase> &object) {
  return impl_->registerObject(object);
}
bool MCPServer::unregisterObject(const std::shared_ptr<RpcBase> &object) {
  return impl_->unregisterObject(object);
}

bool MCPServer::Impl::registerObject(const std::shared_ptr<RpcBase> &object) {
  if (!object) {
    return false;
  }
  // Route by concrete type. ResourceProvider is checked before Resource so a
  // provider (which is not a Resource) is not mis-detected; the two hierarchies
  // are unrelated, but the ordering keeps intent explicit.
  if (auto tool = std::dynamic_pointer_cast<Tool>(object)) {
    return tools_handler_->registerTool(tool);
  }
  if (auto provider = std::dynamic_pointer_cast<ResourceProvider>(object)) {
    return resources_handler_->registerResourceProvider(std::move(provider));
  }
  if (auto resource = std::dynamic_pointer_cast<Resource>(object)) {
    return resources_handler_->registerResource(std::move(resource));
  }
  if (auto tmpl = std::dynamic_pointer_cast<ResourceTemplate>(object)) {
    return resources_handler_->registerResourceTemplate(std::move(tmpl));
  }
  if (auto prompt = std::dynamic_pointer_cast<Prompt>(object)) {
    return prompts_handler_->registerPrompt(std::move(prompt));
  }
  if (auto provider = std::dynamic_pointer_cast<CompletionProvider>(object)) {
    return completion_handler_->registerCompletionProvider(std::move(provider));
  }
  return false;  // Not a recognized registrable type.
}

bool MCPServer::Impl::unregisterObject(const std::shared_ptr<RpcBase> &object) {
  if (!object) {
    return false;
  }
  if (auto tool = std::dynamic_pointer_cast<Tool>(object)) {
    return tools_handler_->unregisterTool(tool);
  }
  if (auto provider = std::dynamic_pointer_cast<ResourceProvider>(object)) {
    return resources_handler_->unregisterResourceProvider(provider);
  }
  if (auto resource = std::dynamic_pointer_cast<Resource>(object)) {
    return resources_handler_->unregisterResource(resource);
  }
  if (auto tmpl = std::dynamic_pointer_cast<ResourceTemplate>(object)) {
    return resources_handler_->unregisterResourceTemplate(tmpl);
  }
  if (auto prompt = std::dynamic_pointer_cast<Prompt>(object)) {
    return prompts_handler_->unregisterPrompt(prompt);
  }
  if (auto provider = std::dynamic_pointer_cast<CompletionProvider>(object)) {
    return completion_handler_->unregisterCompletionProvider(provider);
  }
  return false;
}

bool MCPServer::Impl::hasTools() const { return tools_handler_->hasTools(); }
std::vector<CppMcp::McpHeaderParamSpec> MCPServer::Impl::toolHeaderSpecs(
    const std::string &tool_name) const {
  return tools_handler_->toolHeaderSpecs(tool_name);
}

void MCPServer::Impl::registerBuiltinMethodHandlers() {
  discover_handler_ = std::make_shared<DiscoverHandler>(
      [this]() { return buildServerCapabilities(); });
  registerMethodHandlerInternal(discover_handler_);

  notifications_handler_ = std::make_shared<NotificationsHandler>();
  registerMethodHandlerInternal(notifications_handler_);

  tools_handler_ = std::make_shared<ToolsHandler>();
  registerMethodHandlerInternal(tools_handler_);

  resources_handler_ = std::make_shared<ResourcesHandler>();
  registerMethodHandlerInternal(resources_handler_);

  prompts_handler_ = std::make_shared<PromptsHandler>();
  registerMethodHandlerInternal(prompts_handler_);

  completion_handler_ = std::make_shared<CompletionHandler>();
  registerMethodHandlerInternal(completion_handler_);

  subscriptions_handler_ = std::make_shared<SubscriptionsHandler>(
      [this](const std::string &stream_key, const jsoncons::json &response) {
        closeSubscriptionStream(stream_key, response);
      });
  registerMethodHandlerInternal(subscriptions_handler_);
}

// ==========================================================================
// MCPServer: registration
// ==========================================================================

bool MCPServer::registerMethodHandler(
    const std::shared_ptr<MethodHandler> &handler) {
  return impl_->registerMethodHandler(handler);
}

bool MCPServer::Impl::registerMethodHandler(
    const std::shared_ptr<MethodHandler> &handler) {
  if (!handler) {
    return false;
  }
  std::vector<std::string> method_names;
  method_names.reserve(handler->methodNames().size());
  for (const std::string &method : handler->methodNames()) {
    if (!method.empty()) {
      method_names.push_back(method);
    }
  }
  if (method_names.empty()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(method_handlers_mutex_);
  for (const std::string &method : method_names) {
    if (wire_method_handlers_.find(method) != wire_method_handlers_.end()) {
      return false;
    }
  }
  if (!handler->bindServer(self_)) {
    return false;
  }
  for (const std::string &method : method_names) {
    auto existing = extension_method_handlers_.find(method);
    if (existing != extension_method_handlers_.end() && existing->second &&
        existing->second != handler) {
      bool still_registered = false;
      for (const auto &entry : extension_method_handlers_) {
        if (entry.first != method && entry.second == existing->second) {
          still_registered = true;
          break;
        }
      }
      if (!still_registered) {
        (void)existing->second->bindServer(nullptr);
      }
    }
    extension_method_handlers_[method] = handler;
  }
  return true;
}

void MCPServer::Impl::registerMethodHandlerInternal(
    const std::shared_ptr<WireMethodHandler> &handler) {
  std::lock_guard<std::mutex> lock(method_handlers_mutex_);
  const bool bound = handler->bindServer(self_);
  assert(bound);
  (void)bound;  // Referenced only by assert(); silence -Wunused in NDEBUG.
  for (const std::string &method : handler->methodNames()) {
    if (method.empty()) {
      continue;
    }
    wire_method_handlers_[method] = handler;
  }
}

// ==========================================================================
// MCPServer: introspection / metadata
// ==========================================================================

const std::string &MCPServer::getServerName() const {
  return impl_->getServerName();
}
const std::string &MCPServer::getServerVersion() const {
  return impl_->getServerVersion();
}
std::string MCPServer::getServerInstructions() const {
  return impl_->getServerInstructions();
}

const CppMcp::Implementation &MCPServer::getServerInfo() const {
  return impl_->getServerInfo();
}

const std::string &MCPServer::Impl::getServerName() const {
  return server_info_.name;
}
const std::string &MCPServer::Impl::getServerVersion() const {
  return server_info_.version;
}
std::string MCPServer::Impl::getServerInstructions() const {
  return server_instructions_;
}
const CppMcp::Implementation &MCPServer::Impl::getServerInfo() const {
  return server_info_;
}
const jsoncons::json &MCPServer::Impl::getServerInfoJson() const {
  return server_info_json_;
}

jsoncons::json MCPServer::Impl::buildServerCapabilities() const {
  jsoncons::json capabilities(jsoncons::json_object_arg);
  if (tools_handler_->hasTools()) {
    capabilities["tools"]["listChanged"] = true;
  }
  if (resources_handler_->hasResources() ||
      resources_handler_->hasResourceTemplates()) {
    capabilities["resources"]["listChanged"] = true;
    if (resources_handler_->hasResources()) {
      capabilities["resources"]["subscribe"] = true;
    }
  }
  if (prompts_handler_->hasPrompts()) {
    capabilities["prompts"]["listChanged"] = true;
  }
  if (completion_handler_->hasCompletionProviders()) {
    capabilities["completions"] = jsoncons::json::object();
  }
  if (tools_handler_->hasTaskCapableTools()) {
    capabilities["extensions"][CppMcp::kExtensionTasks] =
        jsoncons::json::object();
  }
  const jsoncons::json experimental = experimentalCapabilitiesJson();
  if (experimental.is_object() && !experimental.empty()) {
    capabilities["experimental"] = experimental;
  }
  return capabilities;
}

bool MCPServer::registerExperimentalCapability(const std::string &key,
                                               std::string value_jsonObj) {
  return impl_->registerExperimentalCapability(key, std::move(value_jsonObj));
}
bool MCPServer::Impl::registerExperimentalCapability(
    const std::string &key, std::string value_jsonObj) {
  const std::optional<jsoncons::json> converted =
      CppMcp::jsonObjToJson(value_jsonObj);
  if (key.empty() || !converted.has_value()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(experimental_mutex_);
  experimental_capabilities_jsonObj_[key] = std::move(value_jsonObj);
  experimental_capabilities_json_[key] = *converted;
  return true;
}
bool MCPServer::unregisterExperimentalCapability(const std::string &key) {
  return impl_->unregisterExperimentalCapability(key);
}
bool MCPServer::Impl::unregisterExperimentalCapability(const std::string &key) {
  std::lock_guard<std::mutex> lock(experimental_mutex_);
  const auto found = experimental_capabilities_jsonObj_.find(key);
  if (found == experimental_capabilities_jsonObj_.end()) {
    return false;
  }
  experimental_capabilities_jsonObj_.erase(found);
  experimental_capabilities_json_.erase(key);
  return true;
}
std::map<std::string, std::string> MCPServer::experimentalCapabilitiesJsonObj()
    const {
  return impl_->experimentalCapabilitiesJsonObj();
}
std::map<std::string, std::string>
MCPServer::Impl::experimentalCapabilitiesJsonObj() const {
  std::lock_guard<std::mutex> lock(experimental_mutex_);
  return experimental_capabilities_jsonObj_;
}
jsoncons::json MCPServer::Impl::experimentalCapabilitiesJson() const {
  std::lock_guard<std::mutex> lock(experimental_mutex_);
  return experimental_capabilities_json_;
}

RateLimiter &MCPServer::rateLimiter() { return impl_->rateLimiter(); }
const RateLimiter &MCPServer::rateLimiter() const {
  return impl_->rateLimiter();
}
RateLimiter &MCPServer::Impl::rateLimiter() { return rate_limiter_; }
const RateLimiter &MCPServer::Impl::rateLimiter() const {
  return rate_limiter_;
}

// ==========================================================================
// MCPServer: auth
// ==========================================================================

CppMcpServer::AuthenticationResult MCPServer::Impl::authenticate(
    const CppMcpServer::AuthContext &context) {
  return auth_helper_.authenticate(context);
}

CppMcpServer::AuthorizationResult MCPServer::Impl::authorize(
    const CppMcpServer::AuthContext &context,
    const CppMcpServer::AuthenticationResult &authentication) const {
  return auth_helper_.authorize(context, authentication);
}

// ==========================================================================
// MCPServer: JSON-RPC dispatch (stateless)
// ==========================================================================

std::optional<jsoncons::json> MCPServer::Impl::handleRequest(
    const jsoncons::json &request) {
  // Inbound JSON-RPC responses are not expected in the stateless model (no
  // server-initiated requests); reject them as invalid client messages.
  if (McpWireProtocol::looksLikeJsonRpcResponse(request)) {
    return McpWireProtocol::makeInvalidRequestResponse(
        McpWireProtocol::responseIdOrNull(request[CppMcp::kKeyId]),
        "Invalid Request: clients must not send JSON-RPC responses");
  }

  // Validate request/notification shape.
  const bool has_id = request.is_object() && request.contains(CppMcp::kKeyId);
  const bool has_method = request.is_object() &&
                          request.contains(CppMcp::kKeyMethod) &&
                          request[CppMcp::kKeyMethod].is_string();
  if (!has_method) {
    if (!has_id) {
      return std::nullopt;  // malformed notification: drop
    }
    return McpWireProtocol::makeInvalidRequestResponse(
        McpWireProtocol::responseIdOrNull(request[CppMcp::kKeyId]),
        "Invalid Request");
  }

  WireRequestContext ctx;
  ctx.method = request[CppMcp::kKeyMethod].as<std::string>();
  ctx.id = has_id ? request[CppMcp::kKeyId] : jsoncons::json(nullptr);
  ctx.progress_token = McpWireProtocol::extractProgressToken(request);

  const bool is_notification = !has_id;

  // Parse + validate the per-request `_meta` capability envelope (SEP-2575).
  if (std::optional<jsoncons::json> meta_error =
          parseAndValidateMeta(request, is_notification, ctx)) {
    return meta_error;
  }

  // Notifications: route to handler if any; never respond.
  if (is_notification) {
    std::shared_ptr<WireMethodHandler> wire_handler;
    std::shared_ptr<MethodHandler> extension_handler;
    {
      std::lock_guard<std::mutex> lock(method_handlers_mutex_);
      auto wire = wire_method_handlers_.find(ctx.method);
      if (wire != wire_method_handlers_.end()) {
        wire_handler = wire->second;
      } else {
        auto extension = extension_method_handlers_.find(ctx.method);
        if (extension != extension_method_handlers_.end()) {
          extension_handler = extension->second;
        }
      }
    }
    if (wire_handler) {
      jsoncons::json response;
      jsoncons::json result;
      try {
        (void)wire_handler->handle(ctx, request, response, result);
      } catch (const std::exception &) {
        // Notifications never receive a response. Drop application exceptions
        // after containment so transport threads remain healthy.
      } catch (...) {
      }
    } else if (extension_handler) {
      try {
        (void)extension_handler->handle(makePublicRequestContext(ctx),
                                        extensionParamsJsonObj(request));
      } catch (...) {
      }
    }
    return std::nullopt;
  }

  // Requests MUST carry a valid id.
  if (!CppMcp::isJsonRpcId(request[CppMcp::kKeyId])) {
    return McpWireProtocol::makeInvalidRequestResponse(
        nullptr, "Invalid Request: invalid id");
  }

  jsoncons::json response = dispatchRequest(request, ctx);
  if (ctx.method ==
          CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen) &&
      !response.contains(CppMcp::kKeyError)) {
    // A successful subscriptions/listen request is long-lived. Its first
    // message is the acknowledgement notification emitted by the handler; the
    // JSON-RPC success response is reserved for a later server-initiated
    // graceful teardown. Errors still return immediately.
    return std::nullopt;
  }
  return response;
}

std::optional<std::string> MCPServer::Impl::handleSerializedRequest(
    std::string_view request) {
  const std::optional<jsoncons::json> parsed =
      CppMcp::parseJson(std::string(request));
  if (!parsed.has_value() || !parsed->is_object()) {
    return std::nullopt;
  }
  const std::optional<jsoncons::json> response = handleRequest(*parsed);
  return response.has_value()
             ? std::optional<std::string>(CppMcp::dumpCompact(*response))
             : std::nullopt;
}

std::optional<jsoncons::json> MCPServer::Impl::parseAndValidateMeta(
    const jsoncons::json &request, bool is_notification,
    WireRequestContext &ctx) {
  const jsoncons::json *meta = nullptr;
  if (const jsoncons::json *params =
          CppMcp::findMember(request, CppMcp::kKeyParams)) {
    if (const jsoncons::json *m = CppMcp::findMember(*params, CppMcp::kKeyMeta);
        m != nullptr && m->is_object()) {
      meta = m;
    }
  }

  if (!is_notification) {
    // Every request carries params._meta with protocol version and
    // capabilities.
    if (meta == nullptr) {
      if (!request.contains(CppMcp::kKeyParams) ||
          !request[CppMcp::kKeyParams].is_object()) {
        return McpWireProtocol::makeInvalidRequestResponse(
            ctx.id,
            "Invalid Request: params object is required for all requests");
      }
      return McpWireProtocol::makeInvalidParamsResponse(
          ctx.id, "Invalid params: params._meta must be an object");
    }

    if (!CppMcpServer::isValidRequestMetaObject(*meta)) {
      return McpWireProtocol::makeInvalidParamsResponse(
          ctx.id,
          "Invalid params: params._meta must match the MCP RequestMetaObject "
          "schema");
    }
    const jsoncons::json *protocol_version =
        CppMcp::findMember(*meta, CppMcp::kMetaProtocolVersion);
    const std::string version = protocol_version->as<std::string>();
    if (!CppMcp::isSupportedMcpProtocolVersion(version)) {
      jsoncons::json error = McpWireProtocol::makeJsonRpcErrorResponse(
          ctx.id, CppMcp::JsonRpcErrorCode::UnsupportedProtocolVersion,
          "Unsupported protocol version");
      jsoncons::json supported(jsoncons::json_array_arg);
      for (const char *supported_version :
           CppMcp::kSupportedMcpProtocolVersions) {
        supported.push_back(std::string(supported_version));
      }
      error[CppMcp::kKeyError][CppMcp::kKeyData]["supported"] =
          std::move(supported);
      error[CppMcp::kKeyError][CppMcp::kKeyData]["requested"] = version;
      return error;
    }
  }

  // Populate the context only after request metadata validation. Notifications
  // use NotificationMetaObject and therefore retain permissive parsing.
  if (meta != nullptr) {
    ctx.protocol_version =
        CppMcp::getStringOr(*meta, CppMcp::kMetaProtocolVersion);
    if (const jsoncons::json *client_info =
            CppMcp::findMember(*meta, CppMcp::kMetaClientInfo)) {
      ctx.client_info = *client_info;
    }
    if (const jsoncons::json *client_capabilities =
            CppMcp::findMember(*meta, CppMcp::kMetaClientCapabilities);
        client_capabilities != nullptr && client_capabilities->is_object()) {
      const std::optional<CppMcp::ClientCapabilities> parsed =
          CppMcp::clientCapabilitiesFromJson(*client_capabilities);
      if (parsed.has_value()) {
        ctx.client_capabilities = *parsed;
      }
    }
    if (const jsoncons::json *log_level =
            CppMcp::findMember(*meta, CppMcp::kMetaLogLevel);
        log_level != nullptr && log_level->is_string()) {
      ctx.log_level = log_level->as<std::string>();
    }
    if (const jsoncons::json *principal =
            CppMcp::findMember(*meta, CppMcp::kMetaPrincipal);
        principal != nullptr && principal->is_string()) {
      ctx.principal = principal->as<std::string>();
    }
    if (const jsoncons::json *scopes =
            CppMcp::findMember(*meta, CppMcp::kMetaGrantedScopes);
        scopes != nullptr && scopes->is_array()) {
      for (const auto &scope : scopes->array_range()) {
        if (scope.is_string()) {
          ctx.granted_scopes.push_back(scope.as<std::string>());
        }
      }
    }
    for (const auto &member : meta->object_range()) {
      const std::string &key(member.key());
      if (key == CppMcp::kKeyProgressToken ||
          key == CppMcp::kMetaProtocolVersion ||
          key == CppMcp::kMetaClientInfo ||
          key == CppMcp::kMetaClientCapabilities ||
          key == CppMcp::kMetaLogLevel || key == CppMcp::kMetaPrincipal ||
          key == CppMcp::kMetaGrantedScopes) {
        continue;
      }
      ctx.additional_meta_jsonval.emplace(
          key, CppMcp::jsonValFromJson(member.value()));
    }
  }

  return std::nullopt;
}

jsoncons::json MCPServer::Impl::dispatchRequest(const jsoncons::json &request,
                                                const WireRequestContext &ctx) {
  jsoncons::json response;
  jsoncons::json result;
  bool handled = false;
  const std::string progress_stream_key = CppMcp::jsonRpcIdToKey(ctx.id);
  progress_registry_.activate(progress_stream_key, ctx.progress_token);

  std::shared_ptr<WireMethodHandler> wire_handler;
  std::shared_ptr<MethodHandler> extension_handler;
  {
    std::lock_guard<std::mutex> lock(method_handlers_mutex_);
    auto wire = wire_method_handlers_.find(ctx.method);
    if (wire != wire_method_handlers_.end()) {
      wire_handler = wire->second;
    } else {
      auto extension = extension_method_handlers_.find(ctx.method);
      if (extension != extension_method_handlers_.end()) {
        extension_handler = extension->second;
      }
    }
  }
  if (wire_handler) {
    try {
      handled = wire_handler->handle(ctx, request, response, result);
    } catch (const std::exception &) {
      Logger::logEvent("Request handler failed");
      McpWireProtocol::setError(response,
                                CppMcp::JsonRpcErrorCode::InternalError,
                                "Request handler failed");
      handled = true;
    } catch (...) {
      Logger::logEvent("Request handler failed");
      McpWireProtocol::setError(response,
                                CppMcp::JsonRpcErrorCode::InternalError,
                                "Request handler failed");
      handled = true;
    }
  } else if (extension_handler) {
    try {
      handled = applyExtensionResult(
          extension_handler->handle(makePublicRequestContext(ctx),
                                    extensionParamsJsonObj(request)),
          response, result);
    } catch (const std::exception &) {
      Logger::logEvent("Extension handler failed");
      McpWireProtocol::setError(response,
                                CppMcp::JsonRpcErrorCode::InternalError,
                                "Extension handler failed");
      handled = true;
    } catch (...) {
      Logger::logEvent("Extension handler failed");
      McpWireProtocol::setError(response,
                                CppMcp::JsonRpcErrorCode::InternalError,
                                "Extension handler failed");
      handled = true;
    }
  }

  if (!handled) {
    response = McpWireProtocol::makeMethodNotFoundResponse(
        request[CppMcp::kKeyId], ctx.method);
  }

  response = McpWireProtocol::finalizeResponseEnvelope(
      request, std::move(response), std::move(result));
  if (response.contains(CppMcp::kKeyResult) &&
      response[CppMcp::kKeyResult].is_object()) {
    jsoncons::json &meta = response[CppMcp::kKeyResult][CppMcp::kKeyMeta];
    if (!meta.is_object()) {
      meta = jsoncons::json::object();
    }
    meta[CppMcp::kMetaServerInfo] = getServerInfoJson();
  }
  progress_registry_.clear(progress_stream_key, ctx.progress_token);
  return response;
}

void MCPServer::onNotificationCancelCall(const CppMcp::RequestId &request_id) {
  impl_->onNotificationCancelCall(CppMcp::requestIdToJson(request_id));
}

void MCPServer::Impl::snapshotHandlers(
    std::vector<std::shared_ptr<WireMethodHandler>> &wire_handlers,
    std::vector<std::shared_ptr<MethodHandler>> &extension_handlers) {
  std::lock_guard<std::mutex> lock(method_handlers_mutex_);
  std::set<WireMethodHandler *> seen_wire;
  for (const auto &kv : wire_method_handlers_) {
    const auto &h = kv.second;
    if (!h || !seen_wire.insert(h.get()).second) {
      continue;
    }
    wire_handlers.push_back(h);
  }
  std::set<MethodHandler *> seen_extensions;
  for (const auto &kv : extension_method_handlers_) {
    const auto &h = kv.second;
    if (!h || !seen_extensions.insert(h.get()).second) {
      continue;
    }
    extension_handlers.push_back(h);
  }
}

void MCPServer::Impl::onNotificationCancelCall(
    const jsoncons::json &request_id) {
  std::vector<std::shared_ptr<WireMethodHandler>> wire_handlers;
  std::vector<std::shared_ptr<MethodHandler>> extension_handlers;
  snapshotHandlers(wire_handlers, extension_handlers);
  for (const auto &h : wire_handlers) {
    (void)h->onNotificationCancelCall(request_id);
  }
  const std::optional<CppMcp::RequestId> typed =
      CppMcp::requestIdFromJson(request_id);
  if (typed.has_value()) {
    for (const auto &h : extension_handlers) {
      (void)h->onNotificationCancelCall(*typed);
    }
  }
}

void MCPServer::Impl::onStreamClosed(const std::string &stream_key) {
  if (stream_key.empty()) {
    return;
  }
  std::vector<std::shared_ptr<WireMethodHandler>> wire_handlers;
  std::vector<std::shared_ptr<MethodHandler>> extension_handlers;
  snapshotHandlers(wire_handlers, extension_handlers);
  for (const auto &h : wire_handlers) {
    h->onStreamClosed(stream_key);
  }
  for (const auto &h : extension_handlers) {
    h->onStreamClosed(stream_key);
  }
}

// ==========================================================================
// MCPServer: notifications
// ==========================================================================

bool MCPServer::sendNotification(const std::string &stream_key,
                                 const std::string &method,
                                 const std::string &params_jsonObj) {
  const std::optional<jsoncons::json> converted =
      CppMcp::jsonObjToJson(params_jsonObj);
  return converted.has_value() &&
         impl_->sendNotification(stream_key, method, *converted);
}

bool MCPServer::Impl::sendNotification(const std::string &stream_key,
                                       const std::string &method,
                                       const jsoncons::json &params) {
  if (stream_key.empty() || method.empty()) {
    return false;
  }
  const jsoncons::json message =
      McpWireProtocol::makeOutgoingNotification(method, params);
  return transport_->sendMessage(stream_key, CppMcp::dumpCompact(message));
}

void MCPServer::Impl::closeSubscriptionStream(const std::string &stream_key,
                                              const jsoncons::json &response) {
  if (stream_key.empty() || !transport_) {
    return;
  }
  jsoncons::json final_response = response;
  if (final_response.is_object() &&
      final_response.contains(CppMcp::kKeyResult) &&
      final_response[CppMcp::kKeyResult].is_object()) {
    jsoncons::json &meta = final_response[CppMcp::kKeyResult][CppMcp::kKeyMeta];
    if (!meta.is_object()) {
      meta = jsoncons::json::object();
    }
    meta[CppMcp::kMetaServerInfo] = getServerInfoJson();
  }
  (void)transport_->sendMessage(stream_key,
                                CppMcp::dumpCompact(final_response));
  transport_->closeStream(stream_key);
}

void MCPServer::broadcastNotification(const std::string &capability_key,
                                      const std::string &method,
                                      const std::string &params_jsonObj) {
  const std::optional<jsoncons::json> converted =
      CppMcp::jsonObjToJson(params_jsonObj);
  if (converted.has_value()) {
    impl_->broadcastNotification(capability_key, method, *converted);
  }
}

bool MCPServer::notifyResourceUpdated(const std::string &uri) {
  return impl_->notifyResourceUpdated(uri);
}

bool MCPServer::notifyTaskUpdated(const std::string &task_id,
                                  const std::string &principal_key,
                                  const std::string &task_jsonObj) {
  const std::optional<jsoncons::json> converted =
      CppMcp::jsonObjToJson(task_jsonObj);
  return converted.has_value() &&
         impl_->notifyTaskUpdated(task_id, principal_key, *converted);
}

bool MCPServer::Impl::notifyResourceUpdated(const std::string &uri) {
  return subscriptions_handler_->notifyResourceUpdated(uri);
}

bool MCPServer::Impl::notifyTaskUpdated(const std::string &task_id,
                                        const std::string &principal_key,
                                        const jsoncons::json &task) {
  return subscriptions_handler_->notifyTask(task_id, principal_key, task);
}

void MCPServer::Impl::broadcastNotification(const std::string &capability_key,
                                            const std::string &method,
                                            const jsoncons::json &params) {
  // Fan out to subscription streams that opted into this notification type.
  subscriptions_handler_->broadcast(capability_key, method, params);
}

bool MCPServer::sendProgressNotification(
    const std::string &stream_key, const CppMcp::ProgressToken &progress_token,
    double progress, double total, const std::string &message) {
  return impl_->sendProgressNotification(
      stream_key, CppMcp::progressTokenToJson(progress_token), progress, total,
      message);
}

bool MCPServer::Impl::sendProgressNotification(
    const std::string &stream_key, const jsoncons::json &progressToken,
    double progress, double total, const std::string &message) {
  if (!std::isfinite(total) || total < 0.0) {
    return false;
  }
  if (!progress_registry_.record(stream_key, progressToken, progress)) {
    return false;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params[CppMcp::kKeyProgressToken] = progressToken;
  params["progress"] = progress;
  if (total > 0) {
    params["total"] = total;
  }
  if (!message.empty()) {
    params[CppMcp::kKeyMessage] = message;
  }
  sendNotification(stream_key,
                   CppMcp::toString(CppMcp::MethodNames::NotificationsProgress),
                   params);
  return true;
}

bool MCPServer::sendLogMessage(const RequestContext &ctx,
                               CppMcp::LogLevel level,
                               const std::string &logger,
                               const std::string &data_jsonval) {
  const std::optional<jsoncons::json> converted =
      CppMcp::jsonValToJson(data_jsonval);
  return converted.has_value() &&
         impl_->sendLogMessage(ctx, level, logger, *converted);
}

bool MCPServer::Impl::sendLogMessage(const RequestContext &ctx,
                                     CppMcp::LogLevel level,
                                     const std::string &logger,
                                     const jsoncons::json &data) {
  // SEP-2577: the client opts in to log notifications per-request via
  // `_meta.io.modelcontextprotocol/logLevel`. If the request set no level, the
  // server MUST NOT send any log notifications for it.
  if (!ctx.logLevel.has_value()) {
    return false;
  }
  // Emit only when this message is at least as severe as the requested
  // threshold. LogLevel is ordered so that a lower numeric value is MORE severe
  // (Emergency=0 .. Debug=7), so "message passes" means level <= threshold.
  if (CppMcp::toInt(level) > CppMcp::toInt(*ctx.logLevel)) {
    return false;
  }

  if (ctx.streamKey.empty()) {
    return false;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["level"] = CppMcp::toString(level);
  if (!logger.empty()) {
    params["logger"] = logger;
  }
  params[CppMcp::kKeyData] = data;
  return sendNotification(
      ctx.streamKey,
      CppMcp::toString(CppMcp::MethodNames::NotificationsMessage), params);
}

}  // namespace CppMcpServer
