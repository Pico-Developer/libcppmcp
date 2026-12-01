// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/MCPClient.h"

#include "private/client/RequestMetadata.h"
#include "private/client/RequestTracker.h"
#include "private/client/Transport/PocoClientTransport.h"
#include "private/client/Transport/StdioClientTransport.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/ThreadPool.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace CppMcpClient {

namespace {

thread_local const void *g_active_event_callback_owner = nullptr;
constexpr std::size_t kMaxClientWorkerThreads = 256;

void validateCreateInfo(const ClientCreateInfo &info) {
  if (!info.protocolVersion.empty() &&
      !CppMcp::isSupportedMcpProtocolVersion(info.protocolVersion)) {
    throw std::invalid_argument(
        "ClientCreateInfo.protocolVersion is unsupported");
  }
  const auto valid_worker_count = [](std::size_t count) {
    return count >= 1 && count <= kMaxClientWorkerThreads;
  };
  if (!valid_worker_count(info.requestThreadCount) ||
      !valid_worker_count(info.subscriptionThreadCount) ||
      !valid_worker_count(info.eventThreadCount)) {
    throw std::invalid_argument(
        "ClientCreateInfo worker counts must be between 1 and 256");
  }
}

ClientEventType notificationEventType(const std::string &method) {
  if (method ==
      CppMcp::toString(CppMcp::MethodNames::NotificationsToolsListChanged)) {
    return ClientEventType::ToolsListChanged;
  }
  if (method ==
      CppMcp::toString(CppMcp::MethodNames::NotificationsPromptsListChanged)) {
    return ClientEventType::PromptsListChanged;
  }
  if (method == CppMcp::toString(
                    CppMcp::MethodNames::NotificationsResourcesListChanged)) {
    return ClientEventType::ResourcesListChanged;
  }
  if (method ==
      CppMcp::toString(CppMcp::MethodNames::NotificationsResourcesUpdated)) {
    return ClientEventType::ResourceUpdated;
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::NotificationsProgress)) {
    return ClientEventType::Progress;
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::NotificationsMessage)) {
    return ClientEventType::LogMessage;
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::NotificationsTasks)) {
    return ClientEventType::TaskUpdated;
  }
  if (method ==
      CppMcp::toString(
          CppMcp::MethodNames::NotificationsSubscriptionsAcknowledged)) {
    return ClientEventType::SubscriptionStarted;
  }
  return ClientEventType::GenericNotification;
}

jsoncons::json localError(const std::string &message) {
  jsoncons::json error(jsoncons::json_object_arg);
  error["message"] = message;
  return error;
}

std::optional<jsoncons::json> parseObject(const std::string &value_jsonObj) {
  return CppMcp::jsonObjToJson(value_jsonObj);
}

jsoncons::json stringMapToJson(
    const std::map<std::string, std::string> &values) {
  jsoncons::json result(jsoncons::json_object_arg);
  for (const auto &entry : values) {
    result[entry.first] = entry.second;
  }
  return result;
}

std::shared_ptr<Transport> makeTransport(const ClientCreateInfo &info) {
  switch (info.transportKind) {
    case CppMcp::TransportKind::StreamableHttp:
      if (info.serverUrl.empty()) {
        throw std::invalid_argument(
            "ClientCreateInfo.serverUrl is required for StreamableHttp");
      }
      return std::make_shared<PocoClientTransport>(info.serverUrl,
                                                   info.protocolVersion);
    case CppMcp::TransportKind::Stdio:
      if (info.command.empty()) {
        throw std::invalid_argument(
            "ClientCreateInfo.command is required for Stdio");
      }
      return std::make_shared<StdioClientTransport>(info.command);
    case CppMcp::TransportKind::Custom:
      if (!info.customTransport) {
        throw std::invalid_argument(
            "ClientCreateInfo.customTransport is required for Custom");
      }
      return info.customTransport;
  }
  throw std::invalid_argument("unknown TransportKind");
}

}  // namespace

class MCPClient::Impl {
 public:
  Impl(MCPClient *owner, ClientCreateInfo info)
      : owner_(owner),
        create_info_(std::move(info)),
        metadata_(makeProtocolVersion(create_info_),
                  makeClientInfo(create_info_),
                  makeClientCapabilities(create_info_)),
        event_callback_(std::move(create_info_.eventCallback)),
        default_timeout_seconds_(
            create_info_.requestTimeoutSeconds > 0.0 &&
                    std::isfinite(create_info_.requestTimeoutSeconds)
                ? create_info_.requestTimeoutSeconds
                : CppMcp::kDefaultRequestTimeoutSeconds) {
    validateCreateInfo(create_info_);
  }

  ~Impl() { stop(); }

  void start();
  void stop();

  RequestHandle call(const std::string &method,
                     const std::string &params_jsonObj, void *user_data,
                     double timeout_seconds);
  void notify(const std::string &method, const std::string &params_jsonObj);
  bool cancel(RequestHandle request_handle);
  bool provideInput(InputHandle input_handle,
                    const CppMcp::InputResponse &response);
  bool rejectInput(InputHandle input_handle, const std::string &error_jsonval);
  RequestHandle discover(void *user_data, double timeout_seconds);
  RequestHandle listTools(void *user_data, double timeout_seconds);
  RequestHandle callTool(const std::string &name,
                         const std::string &arguments_jsonObj, void *user_data,
                         double timeout_seconds);
  RequestHandle listResources(void *user_data, double timeout_seconds);
  RequestHandle readResource(const std::string &uri, void *user_data,
                             double timeout_seconds);
  RequestHandle listResourceTemplates(void *user_data, double timeout_seconds);
  RequestHandle listPrompts(void *user_data, double timeout_seconds);
  RequestHandle getPrompt(const std::string &name,
                          const std::map<std::string, std::string> &arguments,
                          void *user_data, double timeout_seconds);
  RequestHandle complete(
      const CppMcp::CompletionReference &reference,
      const std::string &argument_name, const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments,
      void *user_data, double timeout_seconds);
  RequestHandle listen(const CppMcp::SubscriptionFilter &filter,
                       void *user_data, double timeout_seconds);
  RequestHandle getTask(const std::string &task_id, void *user_data,
                        double timeout_seconds);
  RequestHandle updateTask(
      const std::string &task_id,
      const std::map<std::string, CppMcp::InputResponse> &input_responses,
      void *user_data, double timeout_seconds);
  RequestHandle cancelTask(const std::string &task_id, void *user_data,
                           double timeout_seconds);

 private:
  enum class LifecycleState : std::uint8_t {
    Stopped,
    Starting,
    Started,
    Stopping,
  };

  struct RunResources {
    RunResources(std::uint64_t run_generation,
                 std::shared_ptr<Transport> run_transport,
                 const ClientCreateInfo &info)
        : generation(run_generation),
          transport(std::move(run_transport)),
          request_pool(
              std::make_shared<CppMcp::ThreadPool>(info.requestThreadCount)),
          subscription_pool(std::make_shared<CppMcp::ThreadPool>(
              info.subscriptionThreadCount)),
          event_pool(std::make_shared<CppMcp::ThreadPool>(
              info.eventThreadCount, std::numeric_limits<std::size_t>::max())) {
    }

    std::uint64_t generation = 0;
    std::shared_ptr<Transport> transport;
    std::shared_ptr<CppMcp::ThreadPool> request_pool;
    std::shared_ptr<CppMcp::ThreadPool> subscription_pool;
    std::shared_ptr<CppMcp::ThreadPool> event_pool;
    std::atomic<bool> stopping{false};
    std::thread timeout_thread;
    std::mutex callback_mutex;
    std::condition_variable callback_cv;
    std::size_t pending_callbacks = 0;
  };

  static std::string makeProtocolVersion(const ClientCreateInfo &info);
  static jsoncons::json makeClientInfo(const ClientCreateInfo &info);
  static jsoncons::json makeClientCapabilities(const ClientCreateInfo &info);

  std::shared_ptr<RunResources> currentRun(std::uint64_t generation) const;
  bool ownsRun(const std::shared_ptr<RunResources> &run) const;
  void waitForCallbacks(const std::shared_ptr<RunResources> &run);
  void failStart(const std::shared_ptr<RunResources> &run,
                 const std::string &message);
  RequestHandle callParsed(const std::string &method,
                           const jsoncons::json &params, void *user_data,
                           double timeout_seconds);
  void notifyParsed(const std::string &method, const jsoncons::json &params);
  void sendNotification(const std::shared_ptr<RunResources> &run,
                        const jsoncons::json &message);
  void invokeEventCallback(const std::shared_ptr<RunResources> &run,
                           const EventCallback &callback,
                           const ClientEvent &event);
  void dispatchEvent(const std::shared_ptr<RunResources> &run,
                     ClientEvent event);
  void dispatchTransportError(const std::shared_ptr<RunResources> &run,
                              const std::string &message);
  void scheduleAttempt(const std::shared_ptr<RunResources> &run,
                       RequestHandle request_handle);
  void sendAttempt(const std::shared_ptr<RunResources> &run,
                   RequestHandle request_handle, const std::string &id_key,
                   const jsoncons::json &request);
  void failAttempt(const std::shared_ptr<RunResources> &run,
                   RequestHandle request_handle, const std::string &id_key,
                   const std::string &message);
  void finishClosedStream(const std::shared_ptr<RunResources> &run,
                          RequestHandle request_handle,
                          const std::string &id_key);

  void onInboundMessage(std::uint64_t generation,
                        std::string_view message_jsonObj,
                        const std::optional<CppMcp::RequestId> &request_id);
  void handleResponse(const std::shared_ptr<RunResources> &run,
                      const jsoncons::json &message,
                      const jsoncons::json &request_id);
  void handleNotification(const std::shared_ptr<RunResources> &run,
                          const jsoncons::json &message,
                          const jsoncons::json &request_id);
  void handleInputRequired(const std::shared_ptr<RunResources> &run,
                           RequestHandle request_handle,
                           const jsoncons::json &result);

  void timeoutLoop(const std::shared_ptr<RunResources> &run);

  MCPClient *owner_ = nullptr;
  ClientCreateInfo create_info_;
  RequestMetadata metadata_;
  const EventCallback event_callback_;
  double default_timeout_seconds_ = 0.0;

  std::uint64_t next_run_generation_ = 1;

  std::mutex lifecycle_operation_mutex_;
  mutable std::mutex lifecycle_mutex_;
  LifecycleState lifecycle_state_ = LifecycleState::Stopped;
  std::shared_ptr<RunResources> run_;
  RequestTracker request_tracker_;
  std::mutex timeout_mutex_;
  std::condition_variable timeout_cv_;
};

std::string MCPClient::Impl::makeProtocolVersion(const ClientCreateInfo &info) {
  return info.protocolVersion.empty()
             ? std::string(CppMcp::kDefaultMcpProtocolVersion)
             : info.protocolVersion;
}

jsoncons::json MCPClient::Impl::makeClientInfo(const ClientCreateInfo &info) {
  CppMcp::Implementation implementation = info.implementation;
  if (implementation.name.empty()) {
    implementation.name = "libCppMcp-client";
  }
  if (implementation.version.empty()) {
    implementation.version = CppMcp::kDefaultImplementationVersion;
  }
  const std::optional<jsoncons::json> converted =
      CppMcp::implementationToJson(implementation);
  if (!converted.has_value()) {
    throw std::invalid_argument(
        "ClientCreateInfo.implementation contains invalid metadata");
  }
  return *converted;
}

jsoncons::json MCPClient::Impl::makeClientCapabilities(
    const ClientCreateInfo &info) {
  const std::optional<jsoncons::json> converted =
      CppMcp::clientCapabilitiesToJson(info.capabilities);
  if (!converted.has_value()) {
    throw std::invalid_argument(
        "ClientCreateInfo.capabilities contains invalid capability data");
  }
  return *converted;
}

std::shared_ptr<MCPClient::Impl::RunResources> MCPClient::Impl::currentRun(
    std::uint64_t generation) const {
  std::lock_guard<std::mutex> lock(lifecycle_mutex_);
  if (!run_ || lifecycle_state_ != LifecycleState::Started ||
      (generation != 0 && run_->generation != generation)) {
    return nullptr;
  }
  return run_;
}

bool MCPClient::Impl::ownsRun(const std::shared_ptr<RunResources> &run) const {
  std::lock_guard<std::mutex> lock(lifecycle_mutex_);
  return run_ == run && lifecycle_state_ != LifecycleState::Stopped;
}

void MCPClient::Impl::waitForCallbacks(
    const std::shared_ptr<RunResources> &run) {
  std::unique_lock<std::mutex> lock(run->callback_mutex);
  while (run->pending_callbacks != 0) {
    run->callback_cv.wait(lock);
  }
}

void MCPClient::Impl::failStart(const std::shared_ptr<RunResources> &run,
                                const std::string &message) {
  run->stopping.store(true);
  run->transport->setMessageHandler({});
  try {
    run->transport->stop();
  } catch (...) {
  }
  run->request_pool->join();
  run->subscription_pool->join();
  dispatchTransportError(run, message);
  waitForCallbacks(run);
  run->event_pool->join();
  std::lock_guard<std::mutex> lock(lifecycle_mutex_);
  if (run_ == run) {
    run_.reset();
    lifecycle_state_ = LifecycleState::Stopped;
  }
}

void MCPClient::Impl::start() {
  if (g_active_event_callback_owner == this) {
    throw std::logic_error(
        "MCPClient::start() cannot be called from its event callback");
  }
  std::unique_lock<std::mutex> operation_lock(lifecycle_operation_mutex_);
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (run_ && (run_->request_pool->ownsCurrentThread() ||
                 run_->subscription_pool->ownsCurrentThread() ||
                 run_->event_pool->ownsCurrentThread())) {
      throw std::logic_error(
          "MCPClient::start() cannot be called from a client worker");
    }
  }
  std::shared_ptr<RunResources> run;
  try {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Stopped) {
      return;
    }
    lifecycle_state_ = LifecycleState::Starting;
    run = std::make_shared<RunResources>(
        next_run_generation_++, makeTransport(create_info_), create_info_);
    run_ = run;
  } catch (...) {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    run_.reset();
    lifecycle_state_ = LifecycleState::Stopped;
    throw;
  }

  run->transport->setMessageHandler(
      std::bind(&Impl::onInboundMessage, this, run->generation,
                std::placeholders::_1, std::placeholders::_2));
  run->transport->updateToolDefinitions({});
  bool transport_started = false;
  std::string startup_error = "failed to start MCP transport";
  try {
    transport_started = run->transport->start();
  } catch (const std::exception &exception) {
    startup_error += ": ";
    startup_error += exception.what();
  } catch (...) {
    startup_error += ": unknown error";
  }
  if (!transport_started) {
    failStart(run, startup_error);
    return;
  }

  try {
    run->timeout_thread = std::thread(&Impl::timeoutLoop, this, run);
  } catch (const std::exception &exception) {
    failStart(run, std::string("failed to start client timeout worker: ") +
                       exception.what());
    return;
  } catch (...) {
    failStart(run, "failed to start client timeout worker");
    return;
  }
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (run_ != run || lifecycle_state_ != LifecycleState::Starting) {
      return;
    }
    lifecycle_state_ = LifecycleState::Started;
  }

  ClientEvent event;
  event.type = ClientEventType::Started;
  dispatchEvent(run, std::move(event));
}

void MCPClient::Impl::stop() {
  if (g_active_event_callback_owner == this) {
    throw std::logic_error(
        "MCPClient::stop() cannot be called from its event callback");
  }
  std::unique_lock<std::mutex> operation_lock(lifecycle_operation_mutex_);
  std::shared_ptr<RunResources> run;
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (run_ && (run_->request_pool->ownsCurrentThread() ||
                 run_->subscription_pool->ownsCurrentThread() ||
                 run_->event_pool->ownsCurrentThread())) {
      throw std::logic_error(
          "MCPClient::stop() cannot be called from a client worker");
    }
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return;
    }
    lifecycle_state_ = LifecycleState::Stopping;
    run = run_;
  }
  run->stopping.store(true);
  run->transport->setMessageHandler({});
  timeout_cv_.notify_all();
  if (run->timeout_thread.joinable()) {
    run->timeout_thread.join();
  }

  std::vector<ClientEvent> cancelled_events =
      request_tracker_.cancelAll("client stopped");
  // Remove request state before aborting transport I/O. Otherwise an aborted
  // HTTP request can race stop() and emit RequestFailed for a request that
  // should deterministically terminate as RequestCancelled.
  try {
    run->transport->stop();
  } catch (const std::exception &exception) {
    dispatchTransportError(
        run, std::string("failed to stop MCP transport: ") + exception.what());
  } catch (...) {
    dispatchTransportError(run, "failed to stop MCP transport");
  }
  for (ClientEvent &event : cancelled_events) {
    dispatchEvent(run, std::move(event));
  }

  run->request_pool->join();
  run->subscription_pool->join();
  waitForCallbacks(run);

  ClientEvent stopped_event;
  stopped_event.type = ClientEventType::Stopped;
  dispatchEvent(run, std::move(stopped_event));
  waitForCallbacks(run);
  run->event_pool->join();

  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (run_ == run) {
      run_.reset();
      lifecycle_state_ = LifecycleState::Stopped;
    }
  }
}

RequestHandle MCPClient::Impl::call(const std::string &method,
                                    const std::string &params_jsonObj,
                                    void *user_data, double timeout_seconds) {
  const std::optional<jsoncons::json> parsed = parseObject(params_jsonObj);
  if (method.empty() || !parsed.has_value()) {
    return 0;
  }
  return callParsed(method, *parsed, user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::callParsed(const std::string &method,
                                          const jsoncons::json &params,
                                          void *user_data,
                                          double timeout_seconds) {
  std::shared_ptr<RunResources> run;
  RequestHandle handle = 0;
  {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return 0;
    }
    run = run_;
    handle = request_tracker_.addRequest(
        method, params, user_data,
        timeout_seconds > 0.0 && std::isfinite(timeout_seconds)
            ? timeout_seconds
            : default_timeout_seconds_);
  }
  scheduleAttempt(run, handle);
  return handle;
}

void MCPClient::Impl::notify(const std::string &method,
                             const std::string &params_jsonObj) {
  const std::optional<jsoncons::json> parsed = parseObject(params_jsonObj);
  if (method.empty() || !parsed.has_value()) {
    return;
  }
  notifyParsed(method, *parsed);
}

void MCPClient::Impl::notifyParsed(const std::string &method,
                                   const jsoncons::json &params) {
  std::shared_ptr<RunResources> run;
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return;
    }
    run = run_;
  }
  jsoncons::json message(jsoncons::json_object_arg);
  message[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  message[CppMcp::kKeyMethod] = method;
  jsoncons::json effective_params = params;
  metadata_.inject(effective_params);
  message[CppMcp::kKeyParams] = std::move(effective_params);
  run->request_pool->submit(
      std::bind(&Impl::sendNotification, this, run, std::move(message)));
}

bool MCPClient::Impl::cancel(RequestHandle request_handle) {
  std::shared_ptr<RunResources> run;
  RequestTracker::Cancellation cancellation;
  {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return false;
    }
    run = run_;
    cancellation = request_tracker_.cancel(request_handle, "request cancelled");
  }

  if (!cancellation.found) {
    return false;
  }
  if (cancellation.cancelWireOperation &&
      CppMcp::isJsonRpcId(cancellation.requestId)) {
    const std::optional<CppMcp::RequestId> request_id =
        CppMcp::requestIdFromJson(cancellation.requestId);
    const bool transport_signalled =
        request_id.has_value() && run->transport->cancelRequest(*request_id);
    if (!transport_signalled) {
      jsoncons::json params(jsoncons::json_object_arg);
      params["requestId"] = cancellation.requestId;
      notifyParsed(
          CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled),
          params);
    }
  }
  if (cancellation.event.has_value()) {
    dispatchEvent(run, std::move(*cancellation.event));
  }
  return true;
}

bool MCPClient::Impl::provideInput(InputHandle input_handle,
                                   const CppMcp::InputResponse &response) {
  std::shared_ptr<RunResources> run;
  std::optional<RequestHandle> input_request;
  {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return false;
    }
    run = run_;
    input_request = request_tracker_.provideInput(input_handle, response);
  }
  if (!input_request.has_value()) {
    return false;
  }
  if (*input_request != 0) {
    scheduleAttempt(run, *input_request);
  }
  return true;
}

bool MCPClient::Impl::rejectInput(InputHandle input_handle,
                                  const std::string &error_jsonval) {
  const std::optional<jsoncons::json> parsed =
      CppMcp::jsonValToJson(error_jsonval);
  if (!parsed.has_value()) {
    return false;
  }
  std::shared_ptr<RunResources> run;
  std::optional<ClientEvent> event;
  {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Started || !run_) {
      return false;
    }
    run = run_;
    event = request_tracker_.rejectInput(input_handle, *parsed);
  }

  if (!event.has_value()) {
    return false;
  }
  dispatchEvent(run, std::move(*event));
  return true;
}

void MCPClient::Impl::dispatchEvent(const std::shared_ptr<RunResources> &run,
                                    ClientEvent event) {
  if (!event_callback_) {
    return;
  }
  if (!run || !ownsRun(run)) {
    return;
  }
  EventCallback callback = event_callback_;
  {
    std::lock_guard<std::mutex> lock(run->callback_mutex);
    ++run->pending_callbacks;
  }
  const bool submitted =
      run->event_pool->submit(std::bind(&Impl::invokeEventCallback, this, run,
                                        std::move(callback), std::move(event)));
  if (!submitted) {
    {
      std::lock_guard<std::mutex> lock(run->callback_mutex);
      --run->pending_callbacks;
    }
    run->callback_cv.notify_all();
  }
}

void MCPClient::Impl::sendNotification(const std::shared_ptr<RunResources> &run,
                                       const jsoncons::json &message) {
  if (currentRun(run->generation) != run) {
    return;
  }
  Transport::SendResult result = Transport::SendResult::Failed;
  try {
    const std::string serialized = CppMcp::dumpCompact(message);
    result = run->transport->sendMessage(serialized);
  } catch (const std::exception &exception) {
    dispatchTransportError(
        run, std::string("MCP notification send failed: ") + exception.what());
    return;
  } catch (...) {
    dispatchTransportError(run, "MCP notification send failed");
    return;
  }
  if (result == Transport::SendResult::Failed) {
    dispatchTransportError(run, "failed to send MCP notification");
  }
}

void MCPClient::Impl::invokeEventCallback(
    const std::shared_ptr<RunResources> &run, const EventCallback &callback,
    const ClientEvent &event) {
  const void *previous_callback_owner = g_active_event_callback_owner;
  g_active_event_callback_owner = this;
  try {
    callback(*owner_, event);
  } catch (...) {
  }
  g_active_event_callback_owner = previous_callback_owner;
  {
    std::lock_guard<std::mutex> lock(run->callback_mutex);
    --run->pending_callbacks;
  }
  run->callback_cv.notify_all();
}

void MCPClient::Impl::dispatchTransportError(
    const std::shared_ptr<RunResources> &run, const std::string &message) {
  ClientEvent event;
  event.type = ClientEventType::TransportError;
  event.data_jsonval = CppMcp::jsonValFromJson(localError(message));
  dispatchEvent(run, std::move(event));
}

void MCPClient::Impl::scheduleAttempt(const std::shared_ptr<RunResources> &run,
                                      RequestHandle request_handle) {
  if (currentRun(run->generation) != run) {
    return;
  }
  RequestTracker::PreparedAttempt attempt =
      request_tracker_.prepareAttempt(request_handle, metadata_);
  if (!attempt.found) {
    return;
  }
  if (attempt.failure.has_value()) {
    dispatchEvent(run, std::move(*attempt.failure));
    return;
  }
  timeout_cv_.notify_all();
  const std::shared_ptr<CppMcp::ThreadPool> pool =
      attempt.subscription ? run->subscription_pool : run->request_pool;
  const std::string id_key = attempt.idKey;
  if (!pool->submit(std::bind(&Impl::sendAttempt, this, run, request_handle,
                              std::move(attempt.idKey),
                              std::move(attempt.request)))) {
    failAttempt(run, request_handle, id_key,
                "client stopped before the request could be sent");
  }
}

void MCPClient::Impl::sendAttempt(const std::shared_ptr<RunResources> &run,
                                  RequestHandle request_handle,
                                  const std::string &id_key,
                                  const jsoncons::json &request) {
  if (currentRun(run->generation) != run) {
    return;
  }
  if (!request_tracker_.isAttemptCurrent(request_handle, id_key)) {
    return;
  }
  Transport::SendResult send_result = Transport::SendResult::Failed;
  try {
    const std::string serialized = CppMcp::dumpCompact(request);
    send_result = run->transport->sendMessage(serialized);
  } catch (const std::exception &exception) {
    failAttempt(run, request_handle, id_key,
                std::string("MCP transport send failed: ") + exception.what());
    return;
  } catch (...) {
    failAttempt(run, request_handle, id_key, "MCP transport send failed");
    return;
  }
  if (send_result == Transport::SendResult::Failed) {
    failAttempt(run, request_handle, id_key, "failed to send MCP request");
    return;
  }
  if (send_result == Transport::SendResult::StreamClosed) {
    finishClosedStream(run, request_handle, id_key);
  }
}

void MCPClient::Impl::failAttempt(const std::shared_ptr<RunResources> &run,
                                  RequestHandle request_handle,
                                  const std::string &id_key,
                                  const std::string &message) {
  if (currentRun(run->generation) != run) {
    return;
  }
  std::optional<ClientEvent> event =
      request_tracker_.failAttempt(request_handle, id_key, message);
  if (event.has_value()) {
    dispatchEvent(run, std::move(*event));
  }
}

void MCPClient::Impl::finishClosedStream(
    const std::shared_ptr<RunResources> &run, RequestHandle request_handle,
    const std::string &id_key) {
  if (currentRun(run->generation) != run) {
    return;
  }
  std::optional<ClientEvent> event =
      request_tracker_.finishClosedStream(request_handle, id_key);
  if (event.has_value()) {
    dispatchEvent(run, std::move(*event));
  }
}

void MCPClient::Impl::onInboundMessage(
    std::uint64_t generation, std::string_view message_jsonObj,
    const std::optional<CppMcp::RequestId> &typed_request_id) {
  const std::shared_ptr<RunResources> run = currentRun(generation);
  if (!run) {
    return;
  }
  const std::optional<jsoncons::json> parsed =
      CppMcp::parseJson(std::string(message_jsonObj));
  if (!parsed.has_value()) {
    dispatchTransportError(run, "received malformed MCP message");
    return;
  }
  const jsoncons::json &message = *parsed;
  const jsoncons::json request_id =
      typed_request_id.has_value() ? CppMcp::requestIdToJson(*typed_request_id)
                                   : jsoncons::json::null();
  if (!message.is_object()) {
    dispatchTransportError(run, "received malformed MCP message");
    return;
  }
  if (!message.contains(CppMcp::kKeyId) && CppMcp::isJsonRpcId(request_id) &&
      message.contains(CppMcp::kKeyError)) {
    std::optional<ClientEvent> event =
        request_tracker_.failResponseWithData(request_id, message);
    if (event.has_value()) {
      dispatchEvent(run, std::move(*event));
      return;
    }
  }
  const bool has_method = message.contains(CppMcp::kKeyMethod) &&
                          message[CppMcp::kKeyMethod].is_string();
  const bool has_id = message.contains(CppMcp::kKeyId);
  if (has_method && has_id) {
    dispatchTransportError(
        run, "received unsupported server-initiated JSON-RPC request");
  } else if (has_method) {
    if (!CppMcp::isValidJsonRpcNotification(message)) {
      dispatchTransportError(run, "received malformed JSON-RPC notification");
      return;
    }
    handleNotification(run, message, request_id);
  } else if (has_id) {
    handleResponse(run, message, request_id);
  } else {
    dispatchTransportError(run, "received unclassifiable MCP message");
  }
}

void MCPClient::Impl::handleResponse(const std::shared_ptr<RunResources> &run,
                                     const jsoncons::json &message,
                                     const jsoncons::json &request_id) {
  if (!CppMcp::isJsonRpcId(message[CppMcp::kKeyId])) {
    std::optional<ClientEvent> event = request_tracker_.failResponse(
        request_id, "received a response with an invalid id");
    if (event.has_value()) {
      dispatchEvent(run, std::move(*event));
    } else {
      dispatchTransportError(run, "received response with invalid id");
    }
    return;
  }
  if (CppMcp::isJsonRpcId(request_id) &&
      message[CppMcp::kKeyId] != request_id) {
    std::optional<ClientEvent> event = request_tracker_.failResponse(
        request_id, "received a response with a mismatched id");
    if (event.has_value()) {
      dispatchEvent(run, std::move(*event));
    }
    return;
  }
  if (!CppMcp::isValidJsonRpcResponse(message)) {
    std::optional<ClientEvent> event = request_tracker_.failResponse(
        message[CppMcp::kKeyId], "received malformed JSON-RPC response");
    if (event.has_value()) {
      dispatchEvent(run, std::move(*event));
    } else {
      dispatchTransportError(run, "received malformed JSON-RPC response");
    }
    return;
  }
  RequestTracker::ResponseOutcome outcome =
      request_tracker_.receiveResponse(message);
  if (!outcome.found) {
    return;
  }
  if (!outcome.toolDefinitions.empty()) {
    run->transport->updateToolDefinitions(outcome.toolDefinitions);
  }
  if (outcome.event.has_value()) {
    dispatchEvent(run, std::move(*outcome.event));
  } else if (outcome.inputRequired) {
    handleInputRequired(run, outcome.requestHandle, outcome.result);
  }
}

void MCPClient::Impl::handleInputRequired(
    const std::shared_ptr<RunResources> &run, RequestHandle request_handle,
    const jsoncons::json &result) {
  if (currentRun(run->generation) != run) {
    return;
  }
  RequestTracker::InputOutcome outcome =
      request_tracker_.processInputRequired(request_handle, result);
  timeout_cv_.notify_all();
  if (outcome.failure.has_value()) {
    dispatchEvent(run, std::move(*outcome.failure));
    return;
  }
  for (ClientEvent &event : outcome.events) {
    dispatchEvent(run, std::move(event));
  }
  if (outcome.retry) {
    scheduleAttempt(run, request_handle);
  }
}

void MCPClient::Impl::handleNotification(
    const std::shared_ptr<RunResources> &run, const jsoncons::json &message,
    const jsoncons::json &request_id) {
  ClientEvent event;
  event.method = message[CppMcp::kKeyMethod].as<std::string>();
  const jsoncons::json params = CppMcp::getMemberOr(message, CppMcp::kKeyParams,
                                                    jsoncons::json::object());
  if (!CppMcp::isValidClientNotification(event.method, params)) {
    dispatchTransportError(run,
                           "received malformed MCP notification parameters");
    return;
  }
  if (event.method ==
      CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled)) {
    const jsoncons::json *cancelled_request_id =
        CppMcp::findMember(params, "requestId");
    if (cancelled_request_id != nullptr &&
        CppMcp::isJsonRpcId(*cancelled_request_id)) {
      std::optional<ClientEvent> cancelled =
          request_tracker_.cancelSubscription(*cancelled_request_id,
                                              "server closed the subscription");
      if (cancelled.has_value()) {
        dispatchEvent(run, std::move(*cancelled));
        return;
      }
    }
  }
  event.type = notificationEventType(event.method);
  event.data_jsonval = CppMcp::jsonValFromJson(params);

  request_tracker_.correlateNotification(event, params, request_id);
  dispatchEvent(run, std::move(event));
}

void MCPClient::Impl::timeoutLoop(const std::shared_ptr<RunResources> &run) {
  while (!run->stopping.load()) {
    {
      std::unique_lock<std::mutex> lock(timeout_mutex_);
      timeout_cv_.wait_for(lock, std::chrono::milliseconds(25));
    }
    if (run->stopping.load()) {
      return;
    }
    std::vector<RequestTracker::TimedOutRequest> timed_out =
        request_tracker_.collectTimedOut(std::chrono::steady_clock::now());
    for (RequestTracker::TimedOutRequest &timed_out_request : timed_out) {
      if (currentRun(run->generation) != run) {
        return;
      }
      if (CppMcp::isJsonRpcId(timed_out_request.requestId)) {
        const std::optional<CppMcp::RequestId> request_id =
            CppMcp::requestIdFromJson(timed_out_request.requestId);
        const bool transport_signalled =
            request_id.has_value() &&
            run->transport->cancelRequest(*request_id);
        if (!transport_signalled) {
          jsoncons::json params(jsoncons::json_object_arg);
          params["requestId"] = timed_out_request.requestId;
          notifyParsed(
              CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled),
              params);
        }
      }
      dispatchEvent(run, std::move(timed_out_request.event));
    }
  }
}

RequestHandle MCPClient::Impl::discover(void *user_data,
                                        double timeout_seconds) {
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ServerDiscover),
                    jsoncons::json::object(), user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::listTools(void *user_data,
                                         double timeout_seconds) {
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ToolsList),
                    jsoncons::json::object(), user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::callTool(const std::string &name,
                                        const std::string &arguments_jsonObj,
                                        void *user_data,
                                        double timeout_seconds) {
  const std::optional<jsoncons::json> parsed = parseObject(arguments_jsonObj);
  if (name.empty() || !parsed.has_value()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["name"] = name;
  params["arguments"] = *parsed;
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ToolsCall), params,
                    user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::listResources(void *user_data,
                                             double timeout_seconds) {
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ResourcesList),
                    jsoncons::json::object(), user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::readResource(const std::string &uri,
                                            void *user_data,
                                            double timeout_seconds) {
  if (!CppMcp::isValidUri(uri)) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["uri"] = uri;
  return callParsed(CppMcp::toString(CppMcp::MethodNames::ResourcesRead),
                    params, user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::listResourceTemplates(void *user_data,
                                                     double timeout_seconds) {
  return callParsed(
      CppMcp::toString(CppMcp::MethodNames::ResourcesTemplatesList),
      jsoncons::json::object(), user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::listPrompts(void *user_data,
                                           double timeout_seconds) {
  return callParsed(CppMcp::toString(CppMcp::MethodNames::PromptsList),
                    jsoncons::json::object(), user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::getPrompt(
    const std::string &name,
    const std::map<std::string, std::string> &arguments, void *user_data,
    double timeout_seconds) {
  if (name.empty()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["name"] = name;
  if (!arguments.empty()) {
    params["arguments"] = stringMapToJson(arguments);
  }
  return callParsed(CppMcp::toString(CppMcp::MethodNames::PromptsGet), params,
                    user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::complete(
    const CppMcp::CompletionReference &reference,
    const std::string &argument_name, const std::string &argument_value,
    const std::map<std::string, std::string> &context_arguments,
    void *user_data, double timeout_seconds) {
  const std::optional<jsoncons::json> serialized_reference =
      CppMcp::completionReferenceToJson(reference);
  if (!serialized_reference.has_value() || argument_name.empty()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["ref"] = *serialized_reference;
  params["argument"]["name"] = argument_name;
  params["argument"]["value"] = argument_value;
  if (!context_arguments.empty()) {
    params["context"]["arguments"] = stringMapToJson(context_arguments);
  }
  return callParsed(CppMcp::toString(CppMcp::MethodNames::CompletionComplete),
                    params, user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::listen(const CppMcp::SubscriptionFilter &filter,
                                      void *user_data, double timeout_seconds) {
  const std::optional<jsoncons::json> serialized =
      CppMcp::subscriptionFilterToJson(filter);
  if (!serialized.has_value()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["notifications"] = *serialized;
  return callParsed(CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen),
                    params, user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::getTask(const std::string &task_id,
                                       void *user_data,
                                       double timeout_seconds) {
  if (task_id.empty()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["taskId"] = task_id;
  return callParsed(CppMcp::toString(CppMcp::MethodNames::TasksGet), params,
                    user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::updateTask(
    const std::string &task_id,
    const std::map<std::string, CppMcp::InputResponse> &input_responses,
    void *user_data, double timeout_seconds) {
  if (task_id.empty()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["taskId"] = task_id;
  params[CppMcp::kKeyInputResponses] = jsoncons::json::object();
  for (const auto &entry : input_responses) {
    const std::optional<jsoncons::json> parsed =
        CppMcp::inputResponseToJson(entry.second);
    if (entry.first.empty() || !parsed.has_value()) {
      return 0;
    }
    params[CppMcp::kKeyInputResponses][entry.first] = *parsed;
  }
  return callParsed(CppMcp::toString(CppMcp::MethodNames::TasksUpdate), params,
                    user_data, timeout_seconds);
}

RequestHandle MCPClient::Impl::cancelTask(const std::string &task_id,
                                          void *user_data,
                                          double timeout_seconds) {
  if (task_id.empty()) {
    return 0;
  }
  jsoncons::json params(jsoncons::json_object_arg);
  params["taskId"] = task_id;
  return callParsed(CppMcp::toString(CppMcp::MethodNames::TasksCancel), params,
                    user_data, timeout_seconds);
}

MCPClient::MCPClient(ClientCreateInfo info)
    : impl_(std::make_unique<Impl>(this, std::move(info))) {}

MCPClient::~MCPClient() = default;

void MCPClient::start() { impl_->start(); }

void MCPClient::stop() { impl_->stop(); }

RequestHandle MCPClient::call(const std::string &method,
                              const std::string &params_jsonObj,
                              void *user_data, double timeout_seconds) {
  return impl_->call(method, params_jsonObj, user_data, timeout_seconds);
}

void MCPClient::notify(const std::string &method,
                       const std::string &params_jsonObj) {
  impl_->notify(method, params_jsonObj);
}

bool MCPClient::cancel(RequestHandle request_handle) {
  return impl_->cancel(request_handle);
}

bool MCPClient::provideInput(InputHandle input_handle,
                             const CppMcp::InputResponse &response) {
  return impl_->provideInput(input_handle, response);
}

bool MCPClient::rejectInput(InputHandle input_handle,
                            const std::string &error_jsonval) {
  return impl_->rejectInput(input_handle, error_jsonval);
}

RequestHandle MCPClient::discover(void *user_data, double timeout_seconds) {
  return impl_->discover(user_data, timeout_seconds);
}

RequestHandle MCPClient::listTools(void *user_data, double timeout_seconds) {
  return impl_->listTools(user_data, timeout_seconds);
}

RequestHandle MCPClient::callTool(const std::string &name,
                                  const std::string &arguments_jsonObj,
                                  void *user_data, double timeout_seconds) {
  return impl_->callTool(name, arguments_jsonObj, user_data, timeout_seconds);
}

RequestHandle MCPClient::listResources(void *user_data,
                                       double timeout_seconds) {
  return impl_->listResources(user_data, timeout_seconds);
}

RequestHandle MCPClient::readResource(const std::string &uri, void *user_data,
                                      double timeout_seconds) {
  return impl_->readResource(uri, user_data, timeout_seconds);
}

RequestHandle MCPClient::listResourceTemplates(void *user_data,
                                               double timeout_seconds) {
  return impl_->listResourceTemplates(user_data, timeout_seconds);
}

RequestHandle MCPClient::listPrompts(void *user_data, double timeout_seconds) {
  return impl_->listPrompts(user_data, timeout_seconds);
}

RequestHandle MCPClient::getPrompt(
    const std::string &name,
    const std::map<std::string, std::string> &arguments, void *user_data,
    double timeout_seconds) {
  return impl_->getPrompt(name, arguments, user_data, timeout_seconds);
}

RequestHandle MCPClient::complete(
    const CppMcp::CompletionReference &reference,
    const std::string &argument_name, const std::string &argument_value,
    const std::map<std::string, std::string> &context_arguments,
    void *user_data, double timeout_seconds) {
  return impl_->complete(reference, argument_name, argument_value,
                         context_arguments, user_data, timeout_seconds);
}

RequestHandle MCPClient::listen(const CppMcp::SubscriptionFilter &filter,
                                void *user_data, double timeout_seconds) {
  return impl_->listen(filter, user_data, timeout_seconds);
}

RequestHandle MCPClient::getTask(const std::string &task_id, void *user_data,
                                 double timeout_seconds) {
  return impl_->getTask(task_id, user_data, timeout_seconds);
}

RequestHandle MCPClient::updateTask(
    const std::string &task_id,
    const std::map<std::string, CppMcp::InputResponse> &input_responses,
    void *user_data, double timeout_seconds) {
  return impl_->updateTask(task_id, input_responses, user_data,
                           timeout_seconds);
}

RequestHandle MCPClient::cancelTask(const std::string &task_id, void *user_data,
                                    double timeout_seconds) {
  return impl_->cancelTask(task_id, user_data, timeout_seconds);
}

}  // namespace CppMcpClient
