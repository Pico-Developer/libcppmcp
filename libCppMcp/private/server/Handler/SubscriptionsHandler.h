// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"
#include "private/server/Handler/WireMethodHandler.h"

#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Internal handler for `subscriptions/listen` (SEP-2575).
 *
 * A client opens a long-lived notification stream with `subscriptions/listen`,
 * declaring a filter of what it wants to receive: list-changed notifications
 * for tools/prompts/resources, per-resource update notifications, and task
 * notifications. The listen request's id is the stream key the transport keeps
 * open; the server routes matching notifications to that key.
 */
class SubscriptionsHandler final : public WireMethodHandler {
 public:
  using CloseStreamCallback = std::function<void(
      const std::string &stream_key, const jsoncons::json &response)>;

  explicit SubscriptionsHandler(CloseStreamCallback close_stream_callback);
  ~SubscriptionsHandler() override;

  bool handle(const WireRequestContext &ctx, const jsoncons::json &request,
              jsoncons::json &response, jsoncons::json &result) override;

  /**
   * @brief Routes a list-changed notification to subscribers that opted in.
   * @param capability_key `tools`, `resources`, or `prompts`; empty or unknown
   * keys are ignored.
   * @param method JSON-RPC notification method.
   * @param params JSON-RPC params object.
   */
  void broadcast(const std::string &capability_key, const std::string &method,
                 const jsoncons::json &params);

  /**
   * @brief Emits `notifications/resources/updated` to subscribers of `uri`.
   * @param uri Updated resource URI.
   * @return True if at least one subscriber received the notification.
   */
  bool notifyResourceUpdated(const std::string &uri);

  /**
   * @brief Emits `notifications/tasks` carrying `task` to subscribers of its
   * task id.
   * @param task_id Owning task id.
   * @param principal_key Task owner principal. Must match the subscriber
   * principal.
   * @param task Full DetailedTask JSON.
   * @return True if at least one subscriber received the notification.
   */
  bool notifyTask(const std::string &task_id, const std::string &principal_key,
                  const jsoncons::json &task);

  /**
   * @brief Gracefully closes all subscriptions during server teardown.
   *
   * For each subscription, emits `notifications/cancelled` referencing the
   * listen request id (required on server-initiated stream teardown), then
   * sends the listen request's final empty result and closes its transport
   * stream after removing it from notification routing.
   */
  void closeAllSubscriptions();

  /**
   * @brief Removes a subscription when its stream closes.
   * @param subscription_id Stream key (the listen request id).
   */
  void removeSubscription(const std::string &subscription_id);

  /**
   * @brief Frees the subscription bound to a closed stream (transport hook).
   */
  void onStreamClosed(const std::string &stream_key) override;

  /**
   * @brief On stdio, a client `notifications/cancelled` referencing a
   * `subscriptions/listen` request id tears down that subscription.
   * @return True if a matching subscription was removed.
   */
  bool onNotificationCancelCall(const jsoncons::json &request_id) override;

 private:
  struct Subscription {
    std::string subscription_id;
    jsoncons::json listen_id = nullptr;
    std::string principal;
    bool tools_list_changed = false;
    bool prompts_list_changed = false;
    bool resources_list_changed = false;
    std::set<std::string> resource_uris;
    std::set<std::string> task_ids;
  };

  using Match = std::pair<std::string, jsoncons::json>;

  bool handleListen(const WireRequestContext &ctx,
                    const jsoncons::json &request, jsoncons::json &response,
                    jsoncons::json &result);
  std::vector<Match> matchingListChanged(
      const std::string &capability_key) const;
  std::vector<Match> matchingResource(const std::string &uri) const;
  std::vector<Match> matchingTask(const std::string &task_id,
                                  const std::string &principal_key) const;

  CloseStreamCallback close_stream_callback_;
  mutable std::mutex mutex_;
  std::map<std::string, Subscription> subscriptions_;
};

}  // namespace CppMcpServer
