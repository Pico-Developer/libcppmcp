// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/RequestTracker.h"

#include "private/client/RequestMetadata.h"
#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

#include <cmath>
#include <utility>

namespace CppMcpClient {

namespace {

constexpr std::size_t kMaxMrtrRoundTrips = 8;

std::chrono::steady_clock::time_point deadlineAfter(double timeout_seconds) {
  const auto now = std::chrono::steady_clock::now();
  const double maximum_seconds =
      std::chrono::duration<double>(
          std::chrono::steady_clock::time_point::max() - now)
          .count();
  if (!std::isfinite(timeout_seconds) || timeout_seconds >= maximum_seconds) {
    return std::chrono::steady_clock::time_point::max();
  }
  return now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                   std::chrono::duration<double>(timeout_seconds));
}

bool methodSupportsMrtr(const std::string &method) {
  return method == CppMcp::toString(CppMcp::MethodNames::ToolsCall) ||
         method == CppMcp::toString(CppMcp::MethodNames::PromptsGet) ||
         method == CppMcp::toString(CppMcp::MethodNames::ResourcesRead);
}

jsoncons::json localError(const std::string &message) {
  jsoncons::json error(jsoncons::json_object_arg);
  error["message"] = message;
  return error;
}

ClientEventType inputEventType(const std::string &method) {
  if (method == CppMcp::toString(CppMcp::MethodNames::SamplingCreateMessage)) {
    return ClientEventType::SamplingRequest;
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::ElicitationCreate)) {
    return ClientEventType::ElicitationRequest;
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::RootsList)) {
    return ClientEventType::RootsRequest;
  }
  return ClientEventType::CustomRequest;
}

}  // namespace

RequestHandle RequestTracker::addRequest(const std::string &method,
                                         const jsoncons::json &params,
                                         void *user_data,
                                         double timeout_seconds) {
  PendingRequest request;
  std::lock_guard<std::mutex> lock(mutex_);
  request.handle = nextRequestHandle_++;
  request.userData = user_data;
  request.method = method;
  request.originalParams =
      params.is_object() ? params : jsoncons::json::object();
  request.timeoutSeconds = timeout_seconds;
  const RequestHandle handle = request.handle;
  requests_[handle] = std::move(request);
  return handle;
}

std::vector<ClientEvent> RequestTracker::cancelAll(const std::string &message) {
  std::vector<ClientEvent> events;
  std::lock_guard<std::mutex> lock(mutex_);
  events.reserve(requests_.size());
  for (const auto &entry : requests_) {
    const PendingRequest &request = entry.second;
    ClientEvent event;
    event.type = ClientEventType::RequestCancelled;
    event.requestHandle = request.handle;
    event.userData = request.userData;
    event.method = request.method;
    event.data_jsonval = CppMcp::jsonValFromJson(localError(message));
    events.push_back(std::move(event));
  }
  requests_.clear();
  requestsById_.clear();
  inputs_.clear();
  return events;
}

RequestTracker::Cancellation RequestTracker::cancel(
    RequestHandle request_handle, const std::string &message) {
  Cancellation cancellation;
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  if (it == requests_.end()) {
    return cancellation;
  }
  cancellation.found = true;
  cancellation.requestId = it->second.currentId;
  cancellation.cancelWireOperation =
      it->second.state == State::AwaitingResponse ||
      it->second.state == State::Subscribed;
  cancellation.event = removeRequestLocked(
      request_handle, ClientEventType::RequestCancelled, localError(message));
  return cancellation;
}

std::optional<RequestHandle> RequestTracker::provideInput(
    InputHandle input_handle, const jsoncons::json &result) {
  if (!result.is_object()) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  auto input_it = inputs_.find(input_handle);
  if (input_it == inputs_.end()) {
    return std::nullopt;
  }
  const PendingInput input = input_it->second;
  if (!CppMcp::inputResponseFromJson(input.request, result).has_value()) {
    return std::nullopt;
  }
  inputs_.erase(input_it);

  auto request_it = requests_.find(input.requestHandle);
  if (request_it == requests_.end() ||
      request_it->second.state != State::AwaitingInput) {
    return std::nullopt;
  }
  PendingRequest &request = request_it->second;
  request.inputResponses[input.key] = result;
  request.pendingInputs.erase(input_handle);
  if (!request.pendingInputs.empty()) {
    return RequestHandle{0};
  }
  request.state = State::Preparing;
  return input.requestHandle;
}

std::optional<RequestHandle> RequestTracker::provideInput(
    InputHandle input_handle, const CppMcp::InputResponse &response) {
  CppMcp::InputRequest request;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto input = inputs_.find(input_handle);
    if (input == inputs_.end()) {
      return std::nullopt;
    }
    request = input->second.request;
  }
  const std::optional<jsoncons::json> result =
      CppMcp::inputResponseToJson(response);
  if (!result.has_value() ||
      !CppMcp::inputResponseFromJson(request, *result).has_value()) {
    return std::nullopt;
  }
  return provideInput(input_handle, *result);
}

std::optional<ClientEvent> RequestTracker::rejectInput(
    InputHandle input_handle, const jsoncons::json &error) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto input_it = inputs_.find(input_handle);
  if (input_it == inputs_.end()) {
    return std::nullopt;
  }
  const RequestHandle request_handle = input_it->second.requestHandle;
  inputs_.erase(input_it);
  return removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                             error);
}

RequestTracker::PreparedAttempt RequestTracker::prepareAttempt(
    RequestHandle request_handle, const RequestMetadata &metadata) {
  PreparedAttempt attempt;
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  if (it == requests_.end()) {
    return attempt;
  }
  attempt.found = true;
  PendingRequest &pending = it->second;
  if (pending.roundTrips >= kMaxMrtrRoundTrips) {
    attempt.failure =
        removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                            localError("maximum MRTR round trips exceeded"));
    return attempt;
  }

  jsoncons::json params = pending.originalParams;
  if (!pending.inputResponses.empty()) {
    jsoncons::json responses(jsoncons::json_object_arg);
    for (const auto &entry : pending.inputResponses) {
      responses[entry.first] = entry.second;
    }
    params[CppMcp::kKeyInputResponses] = std::move(responses);
  }
  if (pending.requestState.has_value()) {
    params[CppMcp::kKeyRequestState] = *pending.requestState;
  }
  metadata.inject(params);

  pending.currentId = jsoncons::json(nextJsonRpcId_++);
  pending.currentIdKey = CppMcp::jsonRpcIdToKey(pending.currentId);
  attempt.idKey = pending.currentIdKey;
  pending.state = State::AwaitingResponse;
  pending.deadline = deadlineAfter(pending.timeoutSeconds);
  pending.inputResponses.clear();
  ++pending.roundTrips;
  requestsById_[attempt.idKey] = request_handle;

  attempt.request = jsoncons::json(jsoncons::json_object_arg);
  attempt.request[CppMcp::kKeyJsonRpc] = CppMcp::kJsonRpcVersion;
  attempt.request[CppMcp::kKeyId] = pending.currentId;
  attempt.request[CppMcp::kKeyMethod] = pending.method;
  attempt.request[CppMcp::kKeyParams] = std::move(params);
  attempt.subscription =
      pending.method ==
      CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen);
  return attempt;
}

bool RequestTracker::isAttemptCurrent(RequestHandle request_handle,
                                      const std::string &id_key) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  return it != requests_.end() && it->second.currentIdKey == id_key &&
         it->second.state == State::AwaitingResponse;
}

std::optional<ClientEvent> RequestTracker::failAttempt(
    RequestHandle request_handle, const std::string &id_key,
    const std::string &message) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  if (it == requests_.end() || it->second.currentIdKey != id_key) {
    return std::nullopt;
  }
  return removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                             localError(message));
}

std::optional<ClientEvent> RequestTracker::finishClosedStream(
    RequestHandle request_handle, const std::string &id_key) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  if (it == requests_.end() || it->second.currentIdKey != id_key ||
      (it->second.state != State::AwaitingResponse &&
       it->second.state != State::Subscribed)) {
    return std::nullopt;
  }
  return removeRequestLocked(
      request_handle, ClientEventType::RequestFailed,
      localError("response stream closed before a final response"));
}

std::optional<ClientEvent> RequestTracker::cancelSubscription(
    const jsoncons::json &request_id, const std::string &message) {
  const std::string id_key = CppMcp::jsonRpcIdToKey(request_id);
  if (id_key.empty()) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  auto id_it = requestsById_.find(id_key);
  if (id_it == requestsById_.end()) {
    return std::nullopt;
  }
  auto request_it = requests_.find(id_it->second);
  if (request_it == requests_.end() ||
      request_it->second.method !=
          CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen)) {
    return std::nullopt;
  }
  return removeRequestLocked(id_it->second, ClientEventType::RequestCancelled,
                             localError(message));
}

RequestTracker::ResponseOutcome RequestTracker::receiveResponse(
    const jsoncons::json &message) {
  ResponseOutcome outcome;
  const std::string id_key = CppMcp::jsonRpcIdToKey(message[CppMcp::kKeyId]);
  std::lock_guard<std::mutex> lock(mutex_);
  auto id_it = requestsById_.find(id_key);
  if (id_it == requestsById_.end()) {
    return outcome;
  }
  outcome.found = true;
  outcome.requestHandle = id_it->second;
  auto request_it = requests_.find(outcome.requestHandle);
  if (request_it == requests_.end()) {
    return outcome;
  }
  PendingRequest &pending = request_it->second;
  const bool subscription =
      pending.method ==
      CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen);
  if (!subscription) {
    requestsById_.erase(id_it);
    pending.currentIdKey.clear();
  }

  if (message.contains(CppMcp::kKeyError)) {
    outcome.event = removeRequestLocked(
        outcome.requestHandle, ClientEventType::RequestFailed, message);
    return outcome;
  }

  outcome.result = CppMcp::getMemberOr(message, CppMcp::kKeyResult, nullptr);
  const jsoncons::json *result_type =
      CppMcp::findMember(outcome.result, CppMcp::kKeyResultType);
  if (result_type == nullptr || !result_type->is_string() ||
      result_type->as<std::string>().empty()) {
    outcome.event = removeRequestLocked(
        outcome.requestHandle, ClientEventType::RequestFailed,
        localError("MCP result is missing a valid resultType"));
    return outcome;
  }
  outcome.inputRequired =
      result_type->as<std::string>() == CppMcp::kResultTypeInputRequired;
  if (outcome.inputRequired && !methodSupportsMrtr(pending.method)) {
    outcome.event = removeRequestLocked(
        outcome.requestHandle, ClientEventType::RequestFailed,
        localError("server returned inputRequired for an unsupported method"));
    return outcome;
  }
  if (!outcome.inputRequired &&
      !CppMcp::isValidClientResult(pending.method, outcome.result)) {
    outcome.event = removeRequestLocked(
        outcome.requestHandle, ClientEventType::RequestFailed,
        localError("server returned a malformed result for " + pending.method));
    return outcome;
  }
  if (subscription) {
    outcome.event = removeRequestLocked(
        outcome.requestHandle, ClientEventType::RequestCompleted, message);
  } else if (!outcome.inputRequired) {
    if (pending.method == CppMcp::toString(CppMcp::MethodNames::ToolsList)) {
      const std::optional<CppMcp::ListToolsResult> parsed =
          CppMcp::listToolsResultFromJson(outcome.result);
      if (parsed.has_value()) {
        outcome.toolDefinitions = parsed->tools;
      }
    }
    const ClientEventType type =
        pending.method == CppMcp::toString(CppMcp::MethodNames::ServerDiscover)
            ? ClientEventType::Discovery
            : ClientEventType::RequestCompleted;
    outcome.event = removeRequestLocked(outcome.requestHandle, type, message);
  } else {
    pending.state = State::Preparing;
  }
  return outcome;
}

std::optional<ClientEvent> RequestTracker::failResponse(
    const jsoncons::json &request_id, const std::string &message) {
  return failResponseWithData(request_id, localError(message));
}

std::optional<ClientEvent> RequestTracker::failResponseWithData(
    const jsoncons::json &request_id, const jsoncons::json &error_response) {
  const std::string id_key = CppMcp::jsonRpcIdToKey(request_id);
  if (id_key.empty()) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  auto id_it = requestsById_.find(id_key);
  if (id_it == requestsById_.end()) {
    return std::nullopt;
  }
  return removeRequestLocked(id_it->second, ClientEventType::RequestFailed,
                             error_response);
}

RequestTracker::InputOutcome RequestTracker::processInputRequired(
    RequestHandle request_handle, const jsoncons::json &result) {
  InputOutcome outcome;
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = requests_.find(request_handle);
  if (it == requests_.end()) {
    return outcome;
  }
  PendingRequest &pending = it->second;
  const jsoncons::json *request_state =
      CppMcp::findMember(result, CppMcp::kKeyRequestState);
  if (request_state != nullptr && !request_state->is_string()) {
    outcome.failure = removeRequestLocked(
        request_handle, ClientEventType::RequestFailed,
        localError("inputRequired result has invalid requestState"));
    return outcome;
  }
  pending.requestState =
      request_state == nullptr
          ? std::optional<std::string>{}
          : std::optional<std::string>{request_state->as<std::string>()};

  const jsoncons::json *input_requests_member =
      CppMcp::findMember(result, CppMcp::kKeyInputRequests);
  if (input_requests_member == nullptr && !pending.requestState.has_value()) {
    outcome.failure = removeRequestLocked(
        request_handle, ClientEventType::RequestFailed,
        localError(
            "inputRequired result requires inputRequests or requestState"));
    return outcome;
  }
  const jsoncons::json input_requests = input_requests_member == nullptr
                                            ? jsoncons::json::object()
                                            : *input_requests_member;
  if (!input_requests.is_object()) {
    outcome.failure = removeRequestLocked(
        request_handle, ClientEventType::RequestFailed,
        localError("inputRequired result has invalid inputRequests"));
    return outcome;
  }
  if (input_requests.empty()) {
    pending.state = State::Preparing;
    outcome.retry = true;
    return outcome;
  }

  pending.state = State::AwaitingInput;
  pending.deadline = deadlineAfter(pending.timeoutSeconds);
  for (const auto &member : input_requests.object_range()) {
    if (!member.value().is_object()) {
      outcome.failure =
          removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                              localError("input request must be an object"));
      return outcome;
    }
    const jsoncons::json *params =
        CppMcp::findMember(member.value(), CppMcp::kKeyParams);
    if (params != nullptr && !params->is_object()) {
      outcome.failure = removeRequestLocked(
          request_handle, ClientEventType::RequestFailed,
          localError("input request params must be an object"));
      return outcome;
    }
    const std::string method = member.value().get_value_or<std::string>(
        CppMcp::kKeyMethod, std::string());
    if (method.empty()) {
      outcome.failure =
          removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                              localError("input request is missing method"));
      return outcome;
    }

    const std::optional<CppMcp::InputRequest> parsed_request =
        CppMcp::inputRequestFromJson(member.value());
    if (!parsed_request.has_value()) {
      outcome.failure =
          removeRequestLocked(request_handle, ClientEventType::RequestFailed,
                              localError("input request is malformed"));
      return outcome;
    }
    const InputHandle input_handle = nextInputHandle_++;
    inputs_[input_handle] = PendingInput{
        request_handle, std::string(member.key()), method, *parsed_request};
    pending.pendingInputs.insert(input_handle);

    ClientEvent event;
    event.type = inputEventType(method);
    event.requestHandle = request_handle;
    event.inputHandle = input_handle;
    event.userData = pending.userData;
    event.method = method;
    jsoncons::json event_data(jsoncons::json_object_arg);
    event_data["key"] = std::string(member.key());
    event_data["request"] = member.value();
    if (pending.requestState.has_value()) {
      event_data[CppMcp::kKeyRequestState] = *pending.requestState;
    }
    event.data_jsonval = CppMcp::jsonValFromJson(event_data);
    outcome.events.push_back(std::move(event));
  }
  return outcome;
}

void RequestTracker::correlateNotification(ClientEvent &event,
                                           const jsoncons::json &params,
                                           const jsoncons::json &request_id) {
  if (!params.is_object()) {
    return;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (CppMcp::isJsonRpcId(request_id)) {
    const std::string id_key = CppMcp::jsonRpcIdToKey(request_id);
    auto id_it = requestsById_.find(id_key);
    if (id_it != requestsById_.end()) {
      auto request_it = requests_.find(id_it->second);
      if (request_it != requests_.end()) {
        event.requestHandle = request_it->second.handle;
        event.userData = request_it->second.userData;
        if (event.type == ClientEventType::SubscriptionStarted) {
          request_it->second.state = State::Subscribed;
        }
      }
    }
  }
  if (event.type == ClientEventType::Progress && event.requestHandle == 0 &&
      params.contains(CppMcp::kKeyProgressToken)) {
    const jsoncons::json &token = params[CppMcp::kKeyProgressToken];
    for (const auto &entry : requests_) {
      const jsoncons::json *meta =
          CppMcp::findMember(entry.second.originalParams, CppMcp::kKeyMeta);
      if (meta != nullptr && meta->is_object() &&
          meta->contains(CppMcp::kKeyProgressToken) &&
          (*meta)[CppMcp::kKeyProgressToken] == token) {
        event.requestHandle = entry.second.handle;
        event.userData = entry.second.userData;
        break;
      }
    }
  }

  const jsoncons::json *meta = CppMcp::findMember(params, CppMcp::kKeyMeta);
  if (event.requestHandle != 0 || meta == nullptr || !meta->is_object() ||
      !meta->contains(CppMcp::kMetaSubscriptionId) ||
      !CppMcp::isJsonRpcId((*meta)[CppMcp::kMetaSubscriptionId])) {
    return;
  }
  const std::string id_key =
      CppMcp::jsonRpcIdToKey((*meta)[CppMcp::kMetaSubscriptionId]);
  auto id_it = requestsById_.find(id_key);
  if (id_it == requestsById_.end()) {
    return;
  }
  auto request_it = requests_.find(id_it->second);
  if (request_it == requests_.end()) {
    return;
  }
  event.requestHandle = request_it->second.handle;
  event.userData = request_it->second.userData;
  if (event.type == ClientEventType::SubscriptionStarted) {
    request_it->second.state = State::Subscribed;
  }
}

std::vector<RequestTracker::TimedOutRequest> RequestTracker::collectTimedOut(
    std::chrono::steady_clock::time_point now) {
  std::vector<TimedOutRequest> timed_out;
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<RequestHandle> expired;
  for (const auto &entry : requests_) {
    if ((entry.second.state == State::AwaitingResponse ||
         entry.second.state == State::AwaitingInput) &&
        entry.second.deadline <= now) {
      expired.push_back(entry.first);
    }
  }
  for (const RequestHandle handle : expired) {
    jsoncons::json request_id = nullptr;
    auto request_it = requests_.find(handle);
    const bool cancel_wire_operation =
        request_it != requests_.end() &&
        request_it->second.state == State::AwaitingResponse;
    if (cancel_wire_operation) {
      request_id = request_it->second.currentId;
    }
    std::optional<ClientEvent> event =
        removeRequestLocked(handle, ClientEventType::RequestTimedOut,
                            localError("request timed out"));
    if (event.has_value()) {
      timed_out.push_back(
          TimedOutRequest{std::move(*event), std::move(request_id)});
    }
  }
  return timed_out;
}

std::optional<ClientEvent> RequestTracker::removeRequestLocked(
    RequestHandle request_handle, ClientEventType type,
    const jsoncons::json &data) {
  auto it = requests_.find(request_handle);
  if (it == requests_.end()) {
    return std::nullopt;
  }
  PendingRequest &pending = it->second;
  if (!pending.currentIdKey.empty()) {
    requestsById_.erase(pending.currentIdKey);
  }
  clearInputsLocked(pending);

  ClientEvent event;
  event.type = type;
  event.requestHandle = pending.handle;
  event.userData = pending.userData;
  event.method = pending.method;
  event.data_jsonval = CppMcp::jsonValFromJson(data);
  requests_.erase(it);
  return event;
}

void RequestTracker::clearInputsLocked(PendingRequest &request) {
  for (const InputHandle input_handle : request.pendingInputs) {
    inputs_.erase(input_handle);
  }
  request.pendingInputs.clear();
}

}  // namespace CppMcpClient
