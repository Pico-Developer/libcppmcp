// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Handler/SubscriptionsHandler.h"

#include "private/common/MCPJson.h"
#include "private/server/Handler/WireRequestContext.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"
#include "server/MCPServer.h"

#include <mutex>
#include <set>
#include <vector>

namespace CppMcpServer {

namespace {

bool parseStringSet(const jsoncons::json &value, const std::string &field_name,
                    std::set<std::string> &output, jsoncons::json &response) {
  if (!value.is_array()) {
    McpWireProtocol::setInvalidParams(
        response, "Invalid params: subscriptions/listen notifications." +
                      field_name + " must be an array of strings");
    return false;
  }
  for (const auto &item : value.array_range()) {
    if (!item.is_string()) {
      McpWireProtocol::setInvalidParams(
          response, "Invalid params: subscriptions/listen notifications." +
                        field_name + " must contain only strings");
      return false;
    }
    output.insert(item.as<std::string>());
  }
  return true;
}

bool parseBooleanFilter(const jsoncons::json &notifications,
                        const char *field_name, bool &output,
                        jsoncons::json &accepted, jsoncons::json &response) {
  const jsoncons::json *value = CppMcp::findMember(notifications, field_name);
  if (value == nullptr) {
    return true;
  }
  if (!value->is_bool()) {
    McpWireProtocol::setInvalidParams(
        response, "Invalid params: subscriptions/listen notifications." +
                      std::string(field_name) + " must be a boolean");
    return false;
  }
  output = value->as<bool>();
  if (output) {
    accepted[field_name] = true;
  }
  return true;
}

void setMissingTasksCapability(jsoncons::json &response) {
  jsoncons::json required(jsoncons::json_object_arg);
  required["extensions"][CppMcp::kExtensionTasks] = jsoncons::json::object();
  McpWireProtocol::setMissingRequiredClientCapability(
      response,
      "Client does not support the tasks extension, required for task "
      "notifications",
      std::move(required));
}

// Every message delivered on a subscriptions/listen stream MUST carry
// `_meta.io.modelcontextprotocol/subscriptionId` (= the JSON-RPC id of the
// listen request) so clients can correlate notifications with the originating
// subscription, especially on stdio's single shared channel. See
// basic/patterns/subscriptions.
jsoncons::json withSubscriptionId(jsoncons::json params,
                                  const jsoncons::json &listen_id) {
  if (!params.is_object()) {
    params = jsoncons::json(jsoncons::json_object_arg);
  }
  jsoncons::json &meta = params[CppMcp::kKeyMeta];
  if (!meta.is_object()) {
    meta = jsoncons::json(jsoncons::json_object_arg);
  }
  meta[CppMcp::kMetaSubscriptionId] = listen_id;
  return params;
}

}  // namespace

SubscriptionsHandler::SubscriptionsHandler(
    CloseStreamCallback close_stream_callback)
    : WireMethodHandler(
          {CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen)}),
      close_stream_callback_(std::move(close_stream_callback)) {}

SubscriptionsHandler::~SubscriptionsHandler() = default;

bool SubscriptionsHandler::handle(const WireRequestContext &ctx,
                                  const jsoncons::json &request,
                                  jsoncons::json &response,
                                  jsoncons::json &result) {
  return handleListen(ctx, request, response, result);
}

bool SubscriptionsHandler::handleListen(const WireRequestContext &ctx,
                                        const jsoncons::json &request,
                                        jsoncons::json &response,
                                        jsoncons::json &result) {
  (void)result;
  const std::string method =
      CppMcp::toString(CppMcp::MethodNames::SubscriptionsListen);

  jsoncons::json params;
  if (!McpWireProtocol::requireObjectParams(request, params, response,
                                            method)) {
    return true;
  }
  const jsoncons::json *notifications =
      CppMcp::findMember(params, "notifications");
  if (notifications == nullptr || !notifications->is_object()) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid params: subscriptions/listen requires object "
        "'notifications'");
    return true;
  }

  Subscription sub;
  sub.subscription_id = CppMcp::jsonRpcIdToKey(ctx.id);
  sub.listen_id = ctx.id;
  sub.principal = ctx.principal;
  if (sub.subscription_id.empty()) {
    McpWireProtocol::setInvalidParams(
        response,
        "Invalid Request: subscriptions/listen requires a request id");
    return true;
  }

  jsoncons::json accepted(jsoncons::json_object_arg);
  if (!parseBooleanFilter(*notifications, "toolsListChanged",
                          sub.tools_list_changed, accepted, response) ||
      !parseBooleanFilter(*notifications, "promptsListChanged",
                          sub.prompts_list_changed, accepted, response) ||
      !parseBooleanFilter(*notifications, "resourcesListChanged",
                          sub.resources_list_changed, accepted, response)) {
    return true;
  }

  if (const jsoncons::json *uris =
          CppMcp::findMember(*notifications, "resourceSubscriptions")) {
    if (!parseStringSet(*uris, "resourceSubscriptions", sub.resource_uris,
                        response)) {
      return true;
    }
    accepted["resourceSubscriptions"] = *uris;
  }

  if (const jsoncons::json *task_ids =
          CppMcp::findMember(*notifications, "taskIds")) {
    if (!parseStringSet(*task_ids, "taskIds", sub.task_ids, response)) {
      return true;
    }
    if (!ctx.clientSupportsTasks()) {
      setMissingTasksCapability(response);
      return true;
    }
    accepted["taskIds"] = *task_ids;
  }

  jsoncons::json acknowledgement(jsoncons::json_object_arg);
  acknowledgement["notifications"] = accepted;
  acknowledgement = withSubscriptionId(std::move(acknowledgement), ctx.id);

  // Queue the acknowledgement before publishing the subscription to matching
  // broadcasts. This guarantees it is the first message carrying this
  // subscription ID even when a registry mutation races with listen setup.
  sendNotification(
      sub.subscription_id,
      CppMcp::toString(
          CppMcp::MethodNames::NotificationsSubscriptionsAcknowledged),
      acknowledgement);

  {
    std::lock_guard<std::mutex> lock(mutex_);
    subscriptions_[sub.subscription_id] = std::move(sub);
  }

  // MCPServer suppresses the normal immediate success envelope for a
  // successful subscriptions/listen request. The request remains open until
  // cancellation, transport loss, or server-initiated graceful teardown.
  result["_meta"][CppMcp::kMetaSubscriptionId] = ctx.id;
  return true;
}

void SubscriptionsHandler::broadcast(const std::string &capability_key,
                                     const std::string &method,
                                     const jsoncons::json &params) {
  if (capability_key.empty() || method.empty()) {
    return;
  }
  const std::vector<Match> hits = matchingListChanged(capability_key);
  for (const Match &hit : hits) {
    sendNotification(hit.first, method, withSubscriptionId(params, hit.second));
  }
}

std::vector<SubscriptionsHandler::Match>
SubscriptionsHandler::matchingListChanged(
    const std::string &capability_key) const {
  std::vector<Match> hits;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto &entry : subscriptions_) {
    const Subscription &subscription = entry.second;
    bool matches = false;
    if (capability_key == "tools") {
      matches = subscription.tools_list_changed;
    } else if (capability_key == "prompts") {
      matches = subscription.prompts_list_changed;
    } else if (capability_key == "resources") {
      matches = subscription.resources_list_changed;
    }
    if (matches) {
      hits.emplace_back(entry.first, subscription.listen_id);
    }
  }
  return hits;
}

bool SubscriptionsHandler::notifyResourceUpdated(const std::string &uri) {
  if (uri.empty()) {
    return false;
  }
  const std::vector<Match> hits = matchingResource(uri);
  jsoncons::json params(jsoncons::json_object_arg);
  params["uri"] = uri;
  for (const Match &hit : hits) {
    sendNotification(
        hit.first,
        CppMcp::toString(CppMcp::MethodNames::NotificationsResourcesUpdated),
        withSubscriptionId(params, hit.second));
  }
  return !hits.empty();
}

std::vector<SubscriptionsHandler::Match> SubscriptionsHandler::matchingResource(
    const std::string &uri) const {
  std::vector<Match> hits;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto &entry : subscriptions_) {
    if (entry.second.resource_uris.count(uri) > 0) {
      hits.emplace_back(entry.first, entry.second.listen_id);
    }
  }
  return hits;
}

bool SubscriptionsHandler::notifyTask(const std::string &task_id,
                                      const std::string &principal_key,
                                      const jsoncons::json &task) {
  if (task_id.empty()) {
    return false;
  }
  const std::vector<Match> hits = matchingTask(task_id, principal_key);
  for (const Match &hit : hits) {
    sendNotification(hit.first,
                     CppMcp::toString(CppMcp::MethodNames::NotificationsTasks),
                     withSubscriptionId(task, hit.second));
  }
  return !hits.empty();
}

std::vector<SubscriptionsHandler::Match> SubscriptionsHandler::matchingTask(
    const std::string &task_id, const std::string &principal_key) const {
  std::vector<Match> hits;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto &entry : subscriptions_) {
    const Subscription &subscription = entry.second;
    if (subscription.principal == principal_key &&
        subscription.task_ids.count(task_id) > 0) {
      hits.emplace_back(entry.first, subscription.listen_id);
    }
  }
  return hits;
}

void SubscriptionsHandler::closeAllSubscriptions() {
  std::vector<Subscription> subscriptions;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    subscriptions.reserve(subscriptions_.size());
    for (auto &entry : subscriptions_) {
      subscriptions.push_back(std::move(entry.second));
    }
    subscriptions_.clear();
  }

  for (const Subscription &subscription : subscriptions) {
    // Cancellation requires the server to send notifications/cancelled
    // referencing the subscriptions/listen request id when it tears down the
    // stream (basic/patterns/cancellation). Send it first, then the graceful
    // empty result the subscriptions spec asks for so a client that only
    // tracks one of the two still learns the subscription ended cleanly.
    jsoncons::json cancelled(jsoncons::json_object_arg);
    cancelled["requestId"] = subscription.listen_id;
    cancelled["reason"] = "Server is shutting down";
    sendNotification(
        subscription.subscription_id,
        CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled),
        withSubscriptionId(std::move(cancelled), subscription.listen_id));

    jsoncons::json result(jsoncons::json_object_arg);
    result[CppMcp::kKeyResultType] = CppMcp::kResultTypeComplete;
    result[CppMcp::kKeyMeta][CppMcp::kMetaSubscriptionId] =
        subscription.listen_id;
    jsoncons::json response = McpWireProtocol::makeJsonRpcSuccessResponse(
        subscription.listen_id, std::move(result));
    close_stream_callback_(subscription.subscription_id, response);
  }
}

void SubscriptionsHandler::removeSubscription(
    const std::string &subscription_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  subscriptions_.erase(subscription_id);
}

void SubscriptionsHandler::onStreamClosed(const std::string &stream_key) {
  // The listen stream keyed by `stream_key` (the listen request id) closed;
  // drop its subscription so notifications stop targeting a dead stream and
  // per-subscription state is not leaked. See basic/patterns/subscriptions.
  removeSubscription(stream_key);
}

bool SubscriptionsHandler::onNotificationCancelCall(
    const jsoncons::json &request_id) {
  // stdio has no per-request stream to close; a client cancels a subscription
  // by sending notifications/cancelled referencing the listen request id.
  const std::string key = CppMcp::jsonRpcIdToKey(request_id);
  if (key.empty()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  return subscriptions_.erase(key) > 0;
}

}  // namespace CppMcpServer
