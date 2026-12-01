// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "client/ClientEvent.h"
#include "common/MRTR.h"

#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace CppMcpClient {

class RequestMetadata;

/**
 * @brief Owns MCPClient request, wire-id, and pending-input correlation state.
 *
 * Every method is thread-safe. Protocol I/O and event dispatch remain owned by
 * `MCPClient`; this class only performs state transitions and returns actions.
 */
class RequestTracker {
 public:
  struct Cancellation {
    bool found = false;
    bool cancelWireOperation = false;
    jsoncons::json requestId = nullptr;
    std::optional<ClientEvent> event;
  };

  struct PreparedAttempt {
    bool found = false;
    bool subscription = false;
    std::string idKey;
    jsoncons::json request = nullptr;
    std::optional<ClientEvent> failure;
  };

  struct ResponseOutcome {
    bool found = false;
    RequestHandle requestHandle = 0;
    bool inputRequired = false;
    jsoncons::json result = nullptr;
    std::vector<CppMcp::ToolDefinition> toolDefinitions;
    std::optional<ClientEvent> event;
  };

  struct InputOutcome {
    bool retry = false;
    std::vector<ClientEvent> events;
    std::optional<ClientEvent> failure;
  };

  struct TimedOutRequest {
    ClientEvent event;
    jsoncons::json requestId = nullptr;
  };

  RequestHandle addRequest(const std::string &method,
                           const jsoncons::json &params, void *user_data,
                           double timeout_seconds);
  std::vector<ClientEvent> cancelAll(const std::string &message);
  Cancellation cancel(RequestHandle request_handle, const std::string &message);
  std::optional<RequestHandle> provideInput(InputHandle input_handle,
                                            const jsoncons::json &result);
  std::optional<RequestHandle> provideInput(
      InputHandle input_handle, const CppMcp::InputResponse &response);
  std::optional<ClientEvent> rejectInput(InputHandle input_handle,
                                         const jsoncons::json &error);

  PreparedAttempt prepareAttempt(RequestHandle request_handle,
                                 const RequestMetadata &metadata);
  bool isAttemptCurrent(RequestHandle request_handle,
                        const std::string &id_key) const;
  std::optional<ClientEvent> failAttempt(RequestHandle request_handle,
                                         const std::string &id_key,
                                         const std::string &message);
  std::optional<ClientEvent> finishClosedStream(RequestHandle request_handle,
                                                const std::string &id_key);
  std::optional<ClientEvent> cancelSubscription(
      const jsoncons::json &request_id, const std::string &message);

  ResponseOutcome receiveResponse(const jsoncons::json &message);
  std::optional<ClientEvent> failResponse(const jsoncons::json &request_id,
                                          const std::string &message);
  std::optional<ClientEvent> failResponseWithData(
      const jsoncons::json &request_id, const jsoncons::json &error_response);
  InputOutcome processInputRequired(RequestHandle request_handle,
                                    const jsoncons::json &result);
  void correlateNotification(ClientEvent &event, const jsoncons::json &params,
                             const jsoncons::json &request_id);
  std::vector<TimedOutRequest> collectTimedOut(
      std::chrono::steady_clock::time_point now);

 private:
  enum class State : std::uint8_t {
    Preparing,
    AwaitingResponse,
    AwaitingInput,
    Subscribed,
  };

  struct PendingRequest {
    RequestHandle handle = 0;
    void *userData = nullptr;
    std::string method;
    jsoncons::json originalParams = jsoncons::json::object();
    double timeoutSeconds = 0.0;
    State state = State::Preparing;
    jsoncons::json currentId = nullptr;
    std::string currentIdKey;
    std::chrono::steady_clock::time_point deadline;
    std::optional<std::string> requestState;
    std::map<std::string, jsoncons::json> inputResponses;
    std::set<InputHandle> pendingInputs;
    std::size_t roundTrips = 0;
  };

  struct PendingInput {
    RequestHandle requestHandle = 0;
    std::string key;
    std::string method;
    CppMcp::InputRequest request;
  };

  std::optional<ClientEvent> removeRequestLocked(RequestHandle request_handle,
                                                 ClientEventType type,
                                                 const jsoncons::json &data);
  void clearInputsLocked(PendingRequest &request);

  mutable std::mutex mutex_;
  RequestHandle nextRequestHandle_ = 1;
  std::uint64_t nextJsonRpcId_ = 1;
  InputHandle nextInputHandle_ = 1;
  std::map<RequestHandle, PendingRequest> requests_;
  std::map<std::string, RequestHandle> requestsById_;
  std::map<InputHandle, PendingInput> inputs_;
};

}  // namespace CppMcpClient
