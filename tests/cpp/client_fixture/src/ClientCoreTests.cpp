// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/Transport/PocoClientTransport.h"
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/ThreadPool.h"

#include "client/MCPClient.h"
#include "client/helper/InputRequestEventHelper.h"
#include "common/MCPDefines.h"
#include "common/MRTR.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace CppMcpClient {

namespace {

enum class Behavior : std::uint8_t {
  Complete,
  MalformedResponse,
  MalformedStandardResult,
  MismatchedResponse,
  IdlessError,
  MissingResultType,
  UnsupportedMrtr,
  InvalidMrtr,
  InvalidCanonicalMrtr,
  TypedInputRequired,
  InputRequired,
  StreamClosed,
  ThrowOnSend,
  CorrelatedNotification,
  MalformedNotification,
  MalformedKnownNotification,
  MalformedSerializedMessage,
  SubscriptionCancelled,
  IdleSubscription,
};

void populateCompleteResult(const jsoncons::json &request,
                            jsoncons::json &result) {
  result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
  const std::string method =
      request.get_value_or<std::string>(CppMcp::kKeyMethod, std::string());
  if (method == CppMcp::toString(CppMcp::MethodNames::ToolsList)) {
    result["tools"] = jsoncons::json::array();
    result["ttlMs"] = 0;
    result["cacheScope"] = "private";
  } else if (method == CppMcp::toString(CppMcp::MethodNames::ToolsCall)) {
    result["content"] = jsoncons::json::array();
  }
}

class EventQueue {
 public:
  void push(const ClientEvent &event) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      events_.push_back(event);
    }
    condition_.notify_all();
  }

  std::optional<ClientEvent> waitFor(ClientEventType type,
                                     RequestHandle request_handle) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    for (;;) {
      for (const ClientEvent &event : events_) {
        if (event.type == type &&
            (request_handle == 0 || event.requestHandle == request_handle)) {
          return event;
        }
      }
      if (condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
        return std::nullopt;
      }
    }
  }

  bool contains(ClientEventType type, RequestHandle request_handle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const ClientEvent &event : events_) {
      if (event.type == type &&
          (request_handle == 0 || event.requestHandle == request_handle)) {
        return true;
      }
    }
    return false;
  }

  std::size_t count(ClientEventType type, RequestHandle request_handle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const ClientEvent &event : events_) {
      if (event.type == type &&
          (request_handle == 0 || event.requestHandle == request_handle)) {
        ++count;
      }
    }
    return count;
  }

  std::size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_.size();
  }

 private:
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<ClientEvent> events_;
};

void collectEvent(EventQueue *events, MCPClient &client,
                  const ClientEvent &event) {
  (void)client;
  events->push(event);
}

class LifecycleProbe {
 public:
  void handle(MCPClient &client, const ClientEvent &event) {
    if (event.type != ClientEventType::Started) {
      return;
    }
    bool rejected = false;
    try {
      client.stop();
    } catch (const std::logic_error &) {
      rejected = true;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      callback_stop_rejected_ = rejected;
      done_ = true;
    }
    condition_.notify_all();
  }

  bool waitForResult() {
    std::unique_lock<std::mutex> lock(mutex_);
    return condition_.wait_for(lock, std::chrono::seconds(3), [this] {
      return done_;
    }) && callback_stop_rejected_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  bool done_ = false;
  bool callback_stop_rejected_ = false;
};

class ScriptedTransport final : public Transport {
 public:
  explicit ScriptedTransport(Behavior behavior) : behavior_(behavior) {}

  bool start() override {
    std::lock_guard<std::mutex> lock(mutex_);
    ++start_count_;
    started_ = start_count_ > failed_starts_;
    return started_;
  }

  void stop() override {
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = false;
  }

  SendResult sendMessage(std::string_view message_jsonObj) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!started_) {
        return SendResult::Failed;
      }
    }
    const std::optional<jsoncons::json> parsed =
        CppMcp::parseJson(std::string(message_jsonObj));
    if (!parsed.has_value() || !parsed->is_object()) {
      return SendResult::Failed;
    }
    const jsoncons::json &message = *parsed;
    if (!message.contains(CppMcp::kKeyId)) {
      return SendResult::Accepted;
    }
    if (behavior_ == Behavior::ThrowOnSend) {
      throw std::runtime_error("scripted send failure");
    }
    if (behavior_ == Behavior::StreamClosed) {
      return SendResult::StreamClosed;
    }

    const std::optional<CppMcp::RequestId> request_id =
        CppMcp::requestIdFromJson(message[CppMcp::kKeyId]);
    if (!request_id.has_value()) {
      return SendResult::Failed;
    }
    const jsoncons::json wire_request_id = CppMcp::requestIdToJson(*request_id);
    if (behavior_ == Behavior::MalformedSerializedMessage) {
      dispatchMessage("{", request_id);
      return SendResult::Accepted;
    }
    if (behavior_ == Behavior::CorrelatedNotification) {
      jsoncons::json notification(jsoncons::json_object_arg);
      notification[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
      notification[CppMcp::kKeyMethod] =
          CppMcp::toString(CppMcp::MethodNames::NotificationsProgress);
      notification[CppMcp::kKeyParams][CppMcp::kKeyProgressToken] =
          "core-progress";
      notification[CppMcp::kKeyParams]["progress"] = 1;
      dispatchJson(notification, *request_id);
    }
    if (behavior_ == Behavior::MalformedNotification) {
      jsoncons::json notification(jsoncons::json_object_arg);
      notification[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
      notification[CppMcp::kKeyMethod] =
          CppMcp::toString(CppMcp::MethodNames::NotificationsProgress);
      notification[CppMcp::kKeyParams] = jsoncons::json::array();
      dispatchJson(notification, *request_id);
    }
    if (behavior_ == Behavior::MalformedKnownNotification) {
      jsoncons::json notification(jsoncons::json_object_arg);
      notification[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
      notification[CppMcp::kKeyMethod] =
          CppMcp::toString(CppMcp::MethodNames::NotificationsProgress);
      notification[CppMcp::kKeyParams]["progress"] = 1;
      dispatchJson(notification, *request_id);
    }
    if (behavior_ == Behavior::SubscriptionCancelled) {
      dispatchSubscriptionMessages(*request_id);
      return SendResult::Accepted;
    }
    if (behavior_ == Behavior::IdleSubscription) {
      dispatchSubscriptionAcknowledgement(*request_id);
      {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return release_idle_subscription_; });
      }
      jsoncons::json final_response(jsoncons::json_object_arg);
      final_response[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
      final_response[CppMcp::kKeyId] = wire_request_id;
      populateCompleteResult(message, final_response[CppMcp::kKeyResult]);
      final_response[CppMcp::kKeyResult][CppMcp::kKeyMeta]
                    [CppMcp::kMetaSubscriptionId] = wire_request_id;
      dispatchJson(final_response, *request_id);
      return SendResult::StreamClosed;
    }

    jsoncons::json response(jsoncons::json_object_arg);
    response[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
    response[CppMcp::kKeyId] = wire_request_id;
    switch (behavior_) {
      case Behavior::MalformedResponse:
        response[CppMcp::kKeyResult] = "not-an-object";
        break;
      case Behavior::MalformedStandardResult:
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeComplete;
        break;
      case Behavior::MismatchedResponse:
        response[CppMcp::kKeyId] = "wrong-id";
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeComplete;
        break;
      case Behavior::IdlessError:
        response.erase(CppMcp::kKeyId);
        response[CppMcp::kKeyError][CppMcp::kKeyCode] = -32603;
        response[CppMcp::kKeyError][CppMcp::kKeyMessage] = "scripted error";
        break;
      case Behavior::MissingResultType:
        response[CppMcp::kKeyResult] = jsoncons::json::object();
        break;
      case Behavior::UnsupportedMrtr:
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeInputRequired;
        response[CppMcp::kKeyResult][CppMcp::kKeyRequestState] = "opaque";
        break;
      case Behavior::InvalidMrtr:
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeInputRequired;
        break;
      case Behavior::InputRequired:
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeInputRequired;
        response[CppMcp::kKeyResult][CppMcp::kKeyRequestState] = "opaque";
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["approval"]
                [CppMcp::kKeyMethod] = "com.example/approval";
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["approval"]
                [CppMcp::kKeyParams] = jsoncons::json::object();
        break;
      case Behavior::InvalidCanonicalMrtr:
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeInputRequired;
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["sample"]
                [CppMcp::kKeyMethod] = CppMcp::toString(
                    CppMcp::MethodNames::SamplingCreateMessage);
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["sample"]
                [CppMcp::kKeyParams]["messages"] = jsoncons::json::array();
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["sample"]
                [CppMcp::kKeyParams]["maxTokens"] = "many";
        break;
      case Behavior::TypedInputRequired: {
        const jsoncons::json request_params =
            message.get_value_or<jsoncons::json>(CppMcp::kKeyParams,
                                                 jsoncons::json::object());
        if (request_params.is_object() &&
            request_params.contains(CppMcp::kKeyInputResponses)) {
          populateCompleteResult(message, response[CppMcp::kKeyResult]);
          break;
        }
        response[CppMcp::kKeyResult][CppMcp::kKeyResultType] =
            CppMcp::kResultTypeInputRequired;
        CppMcp::CreateMessageParams sampling_params;
        sampling_params.maxTokens = 10;
        CppMcp::SamplingMessage sampling_message;
        sampling_message.role = CppMcp::MessageRole::User;
        sampling_message.contents.push_back(
            CppMcp::SamplingContent::makeText("Say hello."));
        sampling_params.messages.push_back(std::move(sampling_message));
        response[CppMcp::kKeyResult][CppMcp::kKeyInputRequests]["sample"] =
            *CppMcp::inputRequestToJson(
                CppMcp::makeSamplingInputRequest(sampling_params));
        break;
      }
      case Behavior::Complete:
      case Behavior::CorrelatedNotification:
      case Behavior::MalformedNotification:
      case Behavior::MalformedKnownNotification:
      case Behavior::MalformedSerializedMessage:
        populateCompleteResult(message, response[CppMcp::kKeyResult]);
        break;
      case Behavior::StreamClosed:
      case Behavior::ThrowOnSend:
      case Behavior::SubscriptionCancelled:
      case Behavior::IdleSubscription:
        break;
    }
    dispatchJson(response, *request_id);
    return SendResult::Accepted;
  }

  void failInitialStarts(int count) {
    std::lock_guard<std::mutex> lock(mutex_);
    failed_starts_ = count;
  }

  void releaseIdleSubscription() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      release_idle_subscription_ = true;
    }
    condition_.notify_all();
  }

 private:
  void dispatchJson(const jsoncons::json &message,
                    const CppMcp::RequestId &request_id) {
    const std::string serialized = CppMcp::dumpCompact(message);
    dispatchMessage(serialized, request_id);
  }

  void dispatchSubscriptionAcknowledgement(
      const CppMcp::RequestId &request_id) {
    const jsoncons::json wire_request_id = CppMcp::requestIdToJson(request_id);
    jsoncons::json acknowledged(jsoncons::json_object_arg);
    acknowledged[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
    acknowledged[CppMcp::kKeyMethod] = CppMcp::toString(
        CppMcp::MethodNames::NotificationsSubscriptionsAcknowledged);
    acknowledged[CppMcp::kKeyParams][CppMcp::kKeyMeta]
                [CppMcp::kMetaSubscriptionId] = wire_request_id;
    acknowledged[CppMcp::kKeyParams]["notifications"] =
        jsoncons::json::object();
    dispatchJson(acknowledged, request_id);
  }

  void dispatchSubscriptionMessages(const CppMcp::RequestId &request_id) {
    const jsoncons::json wire_request_id = CppMcp::requestIdToJson(request_id);
    dispatchSubscriptionAcknowledgement(request_id);
    jsoncons::json cancelled(jsoncons::json_object_arg);
    cancelled[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
    cancelled[CppMcp::kKeyMethod] =
        CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled);
    cancelled[CppMcp::kKeyParams]["requestId"] = wire_request_id;
    dispatchJson(cancelled, request_id);
  }

  Behavior behavior_;
  std::mutex mutex_;
  std::condition_variable condition_;
  bool started_ = false;
  bool release_idle_subscription_ = false;
  int start_count_ = 0;
  int failed_starts_ = 0;
};

ClientCreateInfo makeInfo(const std::shared_ptr<ScriptedTransport> &transport,
                          EventQueue &events) {
  ClientCreateInfo info;
  info.implementation.name = "client-core-tests";
  info.implementation.version = "1";
  info.transportKind = CppMcp::TransportKind::Custom;
  info.customTransport = transport;
  info.eventThreadCount = 1;
  info.eventCallback = std::bind(collectEvent, &events, std::placeholders::_1,
                                 std::placeholders::_2);
  return info;
}

bool expect(bool condition, const std::string &message) {
  if (!condition) {
    std::cerr << "client core test failed: " << message << '\n';
  }
  return condition;
}

std::string jsonValue(const jsoncons::json &value) {
  return CppMcp::dumpCompact(value);
}

bool testStartupRetry() {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::Complete);
  transport->failInitialStarts(1);
  MCPClient client(makeInfo(transport, events));
  client.start();
  bool ok =
      expect(events.waitFor(ClientEventType::TransportError, 0).has_value(),
             "startup failure did not emit TransportError");
  client.start();
  ok &= expect(events.waitFor(ClientEventType::Started, 0).has_value(),
               "client did not start after a failed start");
  const RequestHandle request = client.listTools();
  ok &= expect(request != 0, "restarted client rejected a request");
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "restarted client request did not complete");
  client.stop();
  return ok;
}

bool testTerminalFailure(Behavior behavior, const std::string &message,
                         bool list_request = false) {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(behavior);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request =
      list_request ? client.listTools()
                   : client.callTool("test", std::string("{}"), nullptr, 2.0);
  const bool ok =
      expect(request != 0, message + " request was not accepted") &&
      expect(
          events.waitFor(ClientEventType::RequestFailed, request).has_value(),
          message + " did not fail immediately");
  client.stop();
  return ok;
}

bool testInputRejection() {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::InputRequired);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  const std::optional<ClientEvent> input =
      events.waitFor(ClientEventType::CustomRequest, request);
  bool ok = expect(input.has_value(), "custom input event was not emitted");
  if (input.has_value()) {
    jsoncons::json error(jsoncons::json_object_arg);
    error["message"] = "rejected by test";
    const std::string serialized_error = jsonValue(error);
    ok &= expect(client.rejectInput(input->inputHandle, serialized_error),
                 "valid input rejection returned false");
    ok &= expect(!client.rejectInput(input->inputHandle, serialized_error),
                 "stale input rejection returned true");
  }
  ok &= expect(
      events.waitFor(ClientEventType::RequestFailed, request).has_value(),
      "input rejection did not fail its request");
  client.stop();
  return ok;
}

bool testTypedInputResponseValidation() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::TypedInputRequired);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  const std::optional<ClientEvent> input =
      events.waitFor(ClientEventType::SamplingRequest, request);
  bool ok =
      expect(input.has_value() &&
                 InputRequestEventHelper::requestJsonObj(*input).has_value(),
             "typed sampling input event was not emitted");
  if (input.has_value()) {
    CppMcp::InputResponse wrong{CppMcp::ListRootsResult{}};
    ok &= expect(!client.provideInput(input->inputHandle, wrong),
                 "mismatched typed input response was accepted");

    CppMcp::CreateMessageResult sampled;
    sampled.role = CppMcp::MessageRole::Assistant;
    sampled.contents.push_back(CppMcp::SamplingContent::makeText("hello"));
    sampled.model = "core-test";
    CppMcp::InputResponse right{std::move(sampled)};
    ok &= expect(client.provideInput(input->inputHandle, right),
                 "matching typed input response was rejected");
  }
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "typed input request did not complete");
  client.stop();
  return ok;
}

bool testNotificationCorrelation() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::CorrelatedNotification);
  MCPClient client(makeInfo(transport, events));
  client.start();
  int context = 7;
  const RequestHandle request =
      client.callTool("test", std::string("{}"), &context);
  const std::optional<ClientEvent> progress =
      events.waitFor(ClientEventType::Progress, request);
  bool ok = expect(progress.has_value(),
                   "transport-scoped notification was not correlated");
  if (progress.has_value()) {
    ok &= expect(progress->userData == &context,
                 "transport-scoped notification lost user data");
  }
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "correlated request did not complete");
  client.stop();
  return ok;
}

bool testMalformedNotificationIsolation() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::MalformedNotification);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  bool ok =
      expect(events.waitFor(ClientEventType::TransportError, 0).has_value(),
             "malformed notification did not emit TransportError");
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "malformed notification poisoned its request stream");
  client.stop();
  return ok;
}

bool testMalformedKnownNotificationIsolation() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::MalformedKnownNotification);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  bool ok =
      expect(events.waitFor(ClientEventType::TransportError, 0).has_value(),
             "malformed known notification did not emit TransportError");
  ok &= expect(!events.contains(ClientEventType::Progress, request),
               "malformed known notification reached the event callback");
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "malformed known notification poisoned its request stream");
  client.stop();
  return ok;
}

bool testMalformedSerializedMessageIsolation() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::MalformedSerializedMessage);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  bool ok =
      expect(events.waitFor(ClientEventType::TransportError, 0).has_value(),
             "malformed serialized message did not emit TransportError");
  ok &= expect(!events.contains(ClientEventType::RequestCompleted, request),
               "malformed serialized message completed the request");
  client.stop();
  return ok;
}

bool testCompletionEventIsDispatchedOnce() {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::Complete);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.callTool("test");
  bool ok = expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "complete response did not emit RequestCompleted");
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  ok &= expect(events.count(ClientEventType::RequestCompleted, request) == 1,
               "complete response emitted duplicate terminal callbacks");
  client.stop();
  return ok;
}

bool testServerClosedSubscription() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::SubscriptionCancelled);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request = client.listen(CppMcp::SubscriptionFilter());
  bool ok = expect(
      events.waitFor(ClientEventType::SubscriptionStarted, request).has_value(),
      "subscription acknowledgement was not emitted");
  ok &= expect(
      events.waitFor(ClientEventType::RequestCancelled, request).has_value(),
      "server cancellation did not terminate the subscription");
  client.stop();
  return ok;
}

bool testAcknowledgedSubscriptionDoesNotTimeOut() {
  EventQueue events;
  auto transport =
      std::make_shared<ScriptedTransport>(Behavior::IdleSubscription);
  MCPClient client(makeInfo(transport, events));
  client.start();
  const RequestHandle request =
      client.listen(CppMcp::SubscriptionFilter(), nullptr, 0.05);
  bool ok = expect(
      events.waitFor(ClientEventType::SubscriptionStarted, request).has_value(),
      "idle subscription acknowledgement was not emitted");
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  ok &= expect(!events.contains(ClientEventType::RequestTimedOut, request),
               "acknowledged idle subscription used the establishment timeout");
  transport->releaseIdleSubscription();
  ok &= expect(
      events.waitFor(ClientEventType::RequestCompleted, request).has_value(),
      "idle subscription did not accept graceful completion");
  client.stop();
  return ok;
}

bool testHttpCancellationBeforeSend() {
  PocoClientTransport transport("http://127.0.0.1:1/mcp");
  CppMcp::RequestId request_id;
  request_id.value = std::int64_t{17};
  bool ok = expect(transport.cancelRequest(request_id),
                   "HTTP transport rejected pre-send cancellation");

  jsoncons::json request(jsoncons::json_object_arg);
  request[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  request[CppMcp::kKeyId] = CppMcp::requestIdToJson(request_id);
  request[CppMcp::kKeyMethod] =
      CppMcp::toString(CppMcp::MethodNames::ToolsList);
  request[CppMcp::kKeyParams] = jsoncons::json::object();
  const std::string serialized = CppMcp::dumpCompact(request);
  ok &=
      expect(transport.sendMessage(serialized) == Transport::SendResult::Failed,
             "HTTP transport sent a request cancelled before registration");
  return ok;
}

bool testCallbackStopFailsFast() {
  EventQueue events;
  LifecycleProbe probe;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::Complete);
  ClientCreateInfo info = makeInfo(transport, events);
  info.eventCallback = std::bind(&LifecycleProbe::handle, &probe,
                                 std::placeholders::_1, std::placeholders::_2);
  MCPClient client(std::move(info));
  client.start();
  const bool ok = expect(probe.waitForResult(),
                         "stop from event callback did not fail fast");
  client.stop();
  return ok;
}

bool testThreadPoolBoundedAdmissionAndConcurrentJoin() {
  CppMcp::ThreadPool pool(1, 1);
  std::mutex gate_mutex;
  std::condition_variable gate_condition;
  bool release = false;
  bool started = false;
  bool first = pool.submit([&] {
    std::unique_lock<std::mutex> lock(gate_mutex);
    started = true;
    gate_condition.notify_all();
    gate_condition.wait(lock, [&] { return release; });
  });
  {
    std::unique_lock<std::mutex> lock(gate_mutex);
    gate_condition.wait_for(lock, std::chrono::seconds(3),
                            [&] { return started; });
  }
  const bool second = pool.submit([] {});
  const bool rejected = !pool.submit([] {});

  std::atomic<int> joiners_completed{0};
  std::thread first_joiner([&] {
    pool.join();
    ++joiners_completed;
  });
  std::thread second_joiner([&] {
    pool.join();
    ++joiners_completed;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(25));
  bool ok = expect(first && second && rejected,
                   "thread pool did not enforce pending-task capacity");
  ok &= expect(joiners_completed.load() == 0,
               "concurrent join returned before workers drained");
  {
    std::lock_guard<std::mutex> lock(gate_mutex);
    release = true;
  }
  gate_condition.notify_all();
  first_joiner.join();
  second_joiner.join();
  ok &= expect(joiners_completed.load() == 2,
               "concurrent join callers did not both wait for completion");
  return ok;
}

bool testInvalidClientCreateInfo() {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::Complete);
  const auto rejected = [&](ClientCreateInfo info) {
    try {
      MCPClient client(std::move(info));
      return false;
    } catch (const std::invalid_argument &) {
      return true;
    }
  };

  ClientCreateInfo zero_workers = makeInfo(transport, events);
  zero_workers.requestThreadCount = 0;
  bool ok = expect(rejected(std::move(zero_workers)),
                   "zero request worker count should be rejected");

  ClientCreateInfo excessive_workers = makeInfo(transport, events);
  excessive_workers.eventThreadCount = 257;
  ok &= expect(rejected(std::move(excessive_workers)),
               "excessive event worker count should be rejected");

  ClientCreateInfo unsupported_version = makeInfo(transport, events);
  unsupported_version.protocolVersion = "1999-01-01";
  ok &= expect(rejected(std::move(unsupported_version)),
               "unsupported client protocol version should be rejected");

  ClientCreateInfo invalid_capability = makeInfo(transport, events);
  invalid_capability.capabilities.sampling =
      CppMcp::ClientSamplingCapabilities();
  invalid_capability.capabilities.sampling->tools_jsonObj = "true";
  ok &= expect(rejected(std::move(invalid_capability)),
               "non-object serialized capability should be rejected");

  ClientCreateInfo invalid_extension = makeInfo(transport, events);
  invalid_extension.capabilities.extensions_jsonObj["tasks"] =
      std::string("{}");
  ok &= expect(rejected(std::move(invalid_extension)),
               "unprefixed client extension id should be rejected");

  ClientCreateInfo invalid_implementation = makeInfo(transport, events);
  invalid_implementation.implementation.websiteUrl = "not a URI";
  ok &= expect(rejected(std::move(invalid_implementation)),
               "invalid client implementation URI should be rejected");
  return ok;
}

bool testInvalidRequestArgumentsAreRejectedLocally() {
  EventQueue events;
  auto transport = std::make_shared<ScriptedTransport>(Behavior::Complete);
  MCPClient client(makeInfo(transport, events));
  client.start();

  bool ok = expect(events.waitFor(ClientEventType::Started, 0).has_value(),
                   "client did not emit Started before validation checks");
  ok &= expect(client.call("test/echo", "[]") == 0,
               "generic call accepted non-object params");
  ok &= expect(client.callTool("") == 0, "tool call accepted an empty name");
  ok &= expect(client.callTool("test", "[]") == 0,
               "tool call accepted non-object arguments");
  ok &= expect(client.readResource("not a URI") == 0,
               "resource read accepted an invalid URI");
  ok &= expect(client.getPrompt("") == 0,
               "prompt request accepted an empty name");
  CppMcp::CompletionReference malformed_reference;
  malformed_reference.kind = CppMcp::CompletionRefKind::Prompt;
  ok &= expect(client.complete(malformed_reference, "name", "A") == 0,
               "completion accepted a prompt reference without a name");
  CppMcp::CompletionReference valid_reference;
  valid_reference.kind = CppMcp::CompletionRefKind::Prompt;
  valid_reference.value = "test";
  ok &= expect(client.complete(valid_reference, "", "A") == 0,
               "completion accepted an empty argument name");
  CppMcp::CompletionReference invalid_resource;
  invalid_resource.kind = CppMcp::CompletionRefKind::Resource;
  invalid_resource.value = "not a URI template";
  ok &= expect(client.complete(invalid_resource, "name", "A") == 0,
               "completion accepted an invalid Resource Template URI");
  CppMcp::SubscriptionFilter invalid_filter;
  invalid_filter.additional_jsonval["invalid"] = std::string{"{"};
  ok &= expect(client.listen(invalid_filter) == 0,
               "subscription accepted malformed extension filter JSON");
  ok &= expect(client.getTask("") == 0, "tasks/get accepted an empty task id");
  ok &= expect(client.updateTask("", {}) == 0,
               "tasks/update accepted an empty task id");
  std::map<std::string, CppMcp::InputResponse> invalid_responses;
  invalid_responses["q"] = CppMcp::InputResponse{"[]"};
  ok &= expect(client.updateTask("task", invalid_responses) == 0,
               "tasks/update accepted non-object input response");
  invalid_responses.clear();
  invalid_responses[""] = CppMcp::InputResponse{std::string("{}")};
  ok &= expect(client.updateTask("task", invalid_responses) == 0,
               "tasks/update accepted an empty input-response key");
  ok &= expect(client.cancelTask("") == 0,
               "tasks/cancel accepted an empty task id");

  const std::size_t before = events.size();
  client.notify("test/notification", "[]");
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  ok &= expect(events.size() == before,
               "notification accepted non-object params");

  client.stop();
  return ok;
}

}  // namespace

bool runClientCoreTests() {
  return testStartupRetry() &&
         testTerminalFailure(Behavior::MalformedResponse,
                             "malformed response") &&
         testTerminalFailure(Behavior::MalformedStandardResult,
                             "malformed standard result") &&
         testTerminalFailure(Behavior::MismatchedResponse,
                             "mismatched response") &&
         testTerminalFailure(Behavior::IdlessError, "id-less error") &&
         testTerminalFailure(Behavior::MissingResultType,
                             "missing resultType") &&
         testTerminalFailure(Behavior::UnsupportedMrtr, "unsupported MRTR",
                             true) &&
         testTerminalFailure(Behavior::InvalidMrtr, "invalid MRTR") &&
         testTerminalFailure(Behavior::InvalidCanonicalMrtr,
                             "invalid canonical MRTR") &&
         testTerminalFailure(Behavior::StreamClosed, "closed stream") &&
         testTerminalFailure(Behavior::ThrowOnSend, "transport exception") &&
         testInputRejection() && testTypedInputResponseValidation() &&
         testNotificationCorrelation() &&
         testMalformedNotificationIsolation() &&
         testMalformedKnownNotificationIsolation() &&
         testMalformedSerializedMessageIsolation() &&
         testCompletionEventIsDispatchedOnce() &&
         testServerClosedSubscription() &&
         testAcknowledgedSubscriptionDoesNotTimeOut() &&
         testHttpCancellationBeforeSend() && testCallbackStopFailsFast() &&
         testThreadPoolBoundedAdmissionAndConcurrentJoin() &&
         testInvalidClientCreateInfo() &&
         testInvalidRequestArgumentsAreRejectedLocally();
}

}  // namespace CppMcpClient
