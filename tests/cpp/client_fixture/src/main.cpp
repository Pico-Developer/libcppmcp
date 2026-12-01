// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
// Event-driven MCP client integration fixture.

#include "private/common/MCPJson.h"

#include "client/MCPClient.h"
#include "client/helper/ClientEventHelper.h"
#include "client/helper/CompletionEventHelper.h"
#include "client/helper/DiscoveryEventHelper.h"
#include "client/helper/InputRequestEventHelper.h"
#include "client/helper/NotificationEventHelper.h"
#include "client/helper/PromptsEventHelper.h"
#include "client/helper/ResourcesEventHelper.h"
#include "client/helper/TasksEventHelper.h"
#include "client/helper/ToolsEventHelper.h"
#include "common/MRTR.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace CppMcpClient {

namespace {

[[noreturn]] void die(const std::string &message) {
  std::cerr << "ERROR: " << message << '\n';
  std::exit(2);
}

void require(bool condition, const std::string &message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

std::string jsonObject(const jsoncons::json &value) {
  return CppMcp::dumpCompact(value);
}

jsoncons::json parseJson(const std::string &value) {
  return jsoncons::json::parse(value);
}

std::optional<jsoncons::json> structuredContent(const ClientEvent &event) {
  const std::optional<CppMcp::CallToolResult> result =
      ToolsEventHelper::callResult(event);
  if (!result.has_value() || !result->structuredContent_jsonval.has_value()) {
    return std::nullopt;
  }
  return parseJson(*result->structuredContent_jsonval);
}

bool terminal(ClientEventType type) {
  return type == ClientEventType::RequestCompleted ||
         type == ClientEventType::RequestFailed ||
         type == ClientEventType::RequestTimedOut ||
         type == ClientEventType::RequestCancelled ||
         type == ClientEventType::Discovery;
}

class EventCollector {
 public:
  void push(const ClientEvent &event) {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.push_back(event);
    callback_threads_.insert(std::this_thread::get_id());
    condition_.notify_all();
  }

  ClientEvent waitForTerminal(RequestHandle handle,
                              std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!findTerminalLocked(handle).has_value()) {
      if (condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
        break;
      }
    }
    const std::optional<ClientEvent> event = findTerminalLocked(handle);
    require(event.has_value(), "timed out waiting for terminal client event");
    return *event;
  }

  ClientEvent waitForType(ClientEventType type, RequestHandle handle,
                          std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!findTypeLocked(type, handle).has_value()) {
      if (condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
        break;
      }
    }
    const std::optional<ClientEvent> event = findTypeLocked(type, handle);
    require(event.has_value(), "timed out waiting for client event type");
    return *event;
  }

  bool sawType(ClientEventType type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const ClientEvent &event : events_) {
      if (event.type == type) {
        return true;
      }
    }
    return false;
  }

  std::size_t typeCount(ClientEventType type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const ClientEvent &event : events_) {
      if (event.type == type) {
        ++count;
      }
    }
    return count;
  }

  void waitForTypeCount(ClientEventType type, std::size_t count,
                        std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (typeCountLocked(type) < count) {
      if (condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
        break;
      }
    }
    require(typeCountLocked(type) >= count,
            "timed out waiting for client event count");
  }

  std::size_t eventCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_.size();
  }

  bool sawGenericMethod(const std::string &method) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const ClientEvent &event : events_) {
      if (event.type == ClientEventType::GenericNotification &&
          event.method == method) {
        return true;
      }
    }
    return false;
  }

  std::size_t terminalCount(RequestHandle handle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const ClientEvent &event : events_) {
      if (event.requestHandle == handle && terminal(event.type)) {
        ++count;
      }
    }
    return count;
  }

  std::size_t callbackThreadCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return callback_threads_.size();
  }

 private:
  std::optional<ClientEvent> findTerminalLocked(RequestHandle handle) const {
    for (const ClientEvent &event : events_) {
      if (event.requestHandle == handle && terminal(event.type)) {
        return event;
      }
    }
    return std::nullopt;
  }

  std::optional<ClientEvent> findTypeLocked(ClientEventType type,
                                            RequestHandle handle) const {
    for (const ClientEvent &event : events_) {
      if (event.type == type &&
          (handle == 0 || event.requestHandle == handle)) {
        return event;
      }
    }
    return std::nullopt;
  }

  std::size_t typeCountLocked(ClientEventType type) const {
    std::size_t count = 0;
    for (const ClientEvent &event : events_) {
      if (event.type == type) {
        ++count;
      }
    }
    return count;
  }

  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<ClientEvent> events_;
  std::set<std::thread::id> callback_threads_;
};

void handleFixtureEvent(EventCollector *collector,
                        std::atomic<RequestHandle> *callback_request,
                        MCPClient &client, const ClientEvent &event) {
  if (event.type == ClientEventType::Started) {
    callback_request->store(client.listPrompts());
  }
  if (event.type == ClientEventType::RequestCompleted) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  collector->push(event);
}

void collectFixtureEvent(EventCollector *collector, MCPClient &client,
                         const ClientEvent &event) {
  (void)client;
  collector->push(event);
}

enum class Mode : std::uint8_t { Stdio, Http };

void runDiscoveryChecks(MCPClient &client, EventCollector &collector,
                        const std::atomic<RequestHandle> &callback_request) {
  int discovery_context = 11;
  const RequestHandle discovery = client.discover(&discovery_context);
  require(discovery != 0, "discover did not return a request handle");
  ClientEvent discovery_event =
      collector.waitForTerminal(discovery, std::chrono::seconds(8));
  require(discovery_event.type == ClientEventType::Discovery,
          "discover did not emit Discovery");
  require(DiscoveryEventHelper::matches(discovery_event),
          "discovery helper rejected event");
  require(DiscoveryEventHelper::serverName(discovery_event).has_value(),
          "discovery helper missing server name");
  require(DiscoveryEventHelper::hasCapability(discovery_event, "tools"),
          "discovery helper missing tools capability");
  require(discovery_event.userData == &discovery_context,
          "discover userData correlation failed");
  const RequestHandle callback_handle = callback_request.load();
  require(callback_handle != 0,
          "event callback could not submit a non-blocking request");
  require(collector.waitForTerminal(callback_handle, std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "request submitted from event callback did not complete");
}

void runSurfaceChecks(MCPClient &client, EventCollector &collector) {
  int tools_context = 22;
  const RequestHandle tools = client.listTools(&tools_context);
  ClientEvent tools_event =
      collector.waitForTerminal(tools, std::chrono::seconds(8));
  require(tools_event.type == ClientEventType::RequestCompleted,
          "tools/list did not complete");
  require(tools_event.userData == &tools_context,
          "tools/list userData correlation failed");
  require(ToolsEventHelper::isListResult(tools_event),
          "tools helper rejected list event");
  const std::vector<std::string> tool_names =
      ToolsEventHelper::names(tools_event);
  require(!tool_names.empty(), "tools helper returned no names");
  require(ToolsEventHelper::find(tools_event, "test_echo").has_value(),
          "tools helper could not find test_echo");

  // The HTTP transport learns x-mcp-header mappings from tools/list and uses
  // them on later tools/call requests.
  jsoncons::json header_arguments(jsoncons::json_object_arg);
  header_arguments["region"] = "us-west1";
  header_arguments["count"] = 42;
  header_arguments["enabled"] = true;
  header_arguments["text"] = " padded value ";
  header_arguments["nested"]["label"] = "inside";
  ClientEvent header_event = collector.waitForTerminal(
      client.callTool("test_header_params", jsonObject(header_arguments)),
      std::chrono::seconds(8));
  const std::optional<jsoncons::json> header_structured =
      structuredContent(header_event);
  require(header_structured.has_value(),
          "tools helper missing structured content");
  require(
      header_structured
              ->get_value_or<jsoncons::json>("arguments",
                                             jsoncons::json::object())
              .get_value_or<std::string>("region", std::string()) == "us-west1",
      "tool header argument call failed");

  const RequestHandle resources = client.listResources();
  const RequestHandle templates = client.listResourceTemplates();
  const RequestHandle prompts = client.listPrompts();
  const ClientEvent resources_event =
      collector.waitForTerminal(resources, std::chrono::seconds(8));
  require(resources_event.type == ClientEventType::RequestCompleted,
          "resources/list failed");
  const ClientEvent templates_event =
      collector.waitForTerminal(templates, std::chrono::seconds(8));
  require(templates_event.type == ClientEventType::RequestCompleted,
          "resources/templates/list failed");
  const ClientEvent prompts_event =
      collector.waitForTerminal(prompts, std::chrono::seconds(8));
  require(prompts_event.type == ClientEventType::RequestCompleted,
          "prompts/list failed");
  require(!ResourcesEventHelper::uris(resources_event).empty(),
          "resource helper returned no URIs");
  require(!ResourcesEventHelper::uriTemplates(templates_event).empty(),
          "resource helper returned no URI templates");
  require(!PromptsEventHelper::names(prompts_event).empty(),
          "prompt helper returned no names");

  const ClientEvent read_event = collector.waitForTerminal(
      client.readResource("test://static/text"), std::chrono::seconds(8));
  require(read_event.type == ClientEventType::RequestCompleted,
          "resources/read convenience method failed");
  require(!ResourcesEventHelper::textContents(read_event).empty(),
          "resources/read helper returned no text");

  const ClientEvent prompt_event = collector.waitForTerminal(
      client.getPrompt("test_hello", {{"name", "Ada"}}),
      std::chrono::seconds(8));
  require(prompt_event.type == ClientEventType::RequestCompleted,
          "prompts/get convenience method failed");
  const std::vector<std::string> prompt_messages =
      PromptsEventHelper::textMessages(prompt_event);
  require(!prompt_messages.empty() &&
              prompt_messages.front().find("Ada") != std::string::npos,
          "prompts/get helper lost substituted prompt text");

  CppMcp::CompletionReference reference;
  reference.kind = CppMcp::CompletionRefKind::Prompt;
  reference.value = "test_hello";
  const ClientEvent completion_event = collector.waitForTerminal(
      client.complete(reference, "name", "A", {{"language", "English"}}),
      std::chrono::seconds(8));
  require(completion_event.type == ClientEventType::RequestCompleted,
          "completion/complete convenience method failed");
  require(!CompletionEventHelper::values(completion_event).empty(),
          "completion helper returned no values");

  jsoncons::json cancelled_params(jsoncons::json_object_arg);
  cancelled_params["requestId"] = "not-active";
  client.notify(CppMcp::toString(CppMcp::MethodNames::NotificationsCancelled),
                jsonObject(cancelled_params));
  require(collector.waitForTerminal(client.listTools(), std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "notification convenience method disrupted later requests");

  // Several calls are submitted without waiting to prove public calls are
  // non-blocking and transport requests may be active concurrently.
  std::vector<RequestHandle> concurrent;
  for (int index = 0; index < 8; ++index) {
    jsoncons::json params(jsoncons::json_object_arg);
    params["index"] = index;
    concurrent.push_back(client.call("test/echo", jsonObject(params)));
  }
  for (const RequestHandle handle : concurrent) {
    require(collector.waitForTerminal(handle, std::chrono::seconds(8)).type ==
                ClientEventType::RequestCompleted,
            "concurrent echo request failed");
  }
}

void runMrtrChecks(
    MCPClient &client,
    EventCollector &collector) {  // Sampling MRTR: callback supplies the sample
                                  // and the original logical
  // request eventually completes with the same request handle/userData.
  int sampling_context = 33;
  jsoncons::json sampling_arguments(jsoncons::json_object_arg);
  sampling_arguments["question"] = "ping?";
  const RequestHandle sampling = client.callTool(
      "test_sampling", jsonObject(sampling_arguments), &sampling_context);
  ClientEvent sampling_request = collector.waitForType(
      ClientEventType::SamplingRequest, sampling, std::chrono::seconds(8));
  require(sampling_request.userData == &sampling_context,
          "sampling event lost userData");
  const std::optional<CppMcp::CreateMessageRequest> sampling_input =
      InputRequestEventHelper::sampling(sampling_request);
  require(sampling_input.has_value() && sampling_input->params.maxTokens == 100,
          "sampling event missing typed request");
  CppMcp::CreateMessageResult sampled;
  sampled.role = CppMcp::MessageRole::Assistant;
  sampled.contents.push_back(CppMcp::SamplingContent::makeText("pong"));
  sampled.model = "event-model";
  sampled.stopReason = "endTurn";
  CppMcp::InputResponse sampling_response{std::move(sampled)};
  require(client.provideInput(sampling_request.inputHandle, sampling_response),
          "provideInput rejected sampling response");
  ClientEvent sampling_done =
      collector.waitForTerminal(sampling, std::chrono::seconds(8));
  require(sampling_done.type == ClientEventType::RequestCompleted,
          "sampling MRTR did not complete");
  const std::optional<jsoncons::json> sampling_structured =
      structuredContent(sampling_done);
  require(sampling_structured.has_value() &&
              sampling_structured->get_value_or<std::string>(
                  "sampledText", std::string()) == "pong",
          "sampling response did not reach tool retry");

  // Elicitation MRTR.
  const RequestHandle elicitation = client.callTool("test_elicitation");
  ClientEvent elicitation_request =
      collector.waitForType(ClientEventType::ElicitationRequest, elicitation,
                            std::chrono::seconds(8));
  const std::optional<CppMcp::ElicitRequest> elicitation_input =
      InputRequestEventHelper::elicitation(elicitation_request);
  require(elicitation_input.has_value() &&
              elicitation_input->mode == CppMcp::ElicitationMode::Form,
          "elicitation event missing typed request");
  CppMcp::ElicitResult elicited;
  elicited.action = CppMcp::ElicitationAction::Accept;
  elicited.content = std::map<std::string, CppMcp::ElicitationValue>();
  (*elicited.content)["name"] = std::string("Ada");
  CppMcp::InputResponse elicitation_response{std::move(elicited)};
  require(client.provideInput(elicitation_request.inputHandle,
                              elicitation_response),
          "provideInput rejected elicitation response");
  const ClientEvent elicitation_done =
      collector.waitForTerminal(elicitation, std::chrono::seconds(8));
  const std::optional<jsoncons::json> elicitation_structured =
      structuredContent(elicitation_done);
  require(
      elicitation_structured.has_value() &&
          elicitation_structured
                  ->get_value_or<jsoncons::json>("content",
                                                 jsoncons::json::object())
                  .get_value_or<std::string>("name", std::string()) == "Ada",
      "elicitation response did not reach tool retry");

  // Roots MRTR.
  const RequestHandle roots = client.callTool("test_roots");
  ClientEvent roots_request = collector.waitForType(
      ClientEventType::RootsRequest, roots, std::chrono::seconds(8));
  const std::optional<CppMcp::ListRootsRequest> roots_input =
      InputRequestEventHelper::roots(roots_request);
  require(roots_input.has_value(), "roots event missing typed request");
  CppMcp::ListRootsResult roots_result;
  CppMcp::Root root;
  root.uri = "file:///tmp/event";
  root.name = "event";
  roots_result.roots.push_back(std::move(root));
  CppMcp::InputResponse roots_response{std::move(roots_result)};
  require(client.provideInput(roots_request.inputHandle, roots_response),
          "provideInput rejected roots response");
  require(collector.waitForTerminal(roots, std::chrono::seconds(8)).type ==
              ClientEventType::RequestCompleted,
          "roots MRTR did not complete");

  // Unknown but structurally valid MRTR methods are surfaced as CustomRequest.
  int custom_context = 66;
  const RequestHandle custom =
      client.callTool("test_custom_input", std::string("{}"), &custom_context);
  ClientEvent custom_request = collector.waitForType(
      ClientEventType::CustomRequest, custom, std::chrono::seconds(8));
  require(InputRequestEventHelper::matches(custom_request),
          "input helper rejected custom request");
  require(InputRequestEventHelper::isCustom(custom_request),
          "input helper did not classify custom request");
  require(InputRequestEventHelper::key(custom_request) == "custom",
          "input helper lost custom key");
  require(InputRequestEventHelper::paramsJsonObj(custom_request).has_value(),
          "input helper lost custom params");
  require(custom_request.userData == &custom_context,
          "custom request event lost userData");
  require(custom_request.method == "com.example/confirm",
          "custom request event lost method");
  const std::optional<std::string> custom_request_object =
      InputRequestEventHelper::requestJsonObj(custom_request);
  require(custom_request_object.has_value() &&
              jsoncons::json::parse(*custom_request_object)
                      .get_value_or<std::string>("method", std::string()) ==
                  "com.example/confirm",
          "custom request event lost request object");
  jsoncons::json custom_result(jsoncons::json_object_arg);
  custom_result["approved"] = true;
  require(client.provideInput(custom_request.inputHandle,
                              CppMcp::InputResponse{jsonObject(custom_result)}),
          "provideInput rejected custom response");
  ClientEvent custom_done =
      collector.waitForTerminal(custom, std::chrono::seconds(8));
  require(custom_done.type == ClientEventType::RequestCompleted,
          "custom MRTR request did not complete");
  const std::optional<jsoncons::json> custom_structured =
      structuredContent(custom_done);
  require(custom_structured.has_value() &&
              custom_structured
                  ->get_value_or<jsoncons::json>("response",
                                                 jsoncons::json::object())
                  .get_value_or<bool>("approved", false),
          "custom response did not reach tool retry");
  require(custom_structured.has_value() &&
              custom_structured->get_value_or<std::string>(
                  "requestState", std::string()) == "custom-input",
          "custom requestState was not echoed on retry");

  const std::size_t custom_event_count =
      collector.typeCount(ClientEventType::CustomRequest);
  jsoncons::json invalid_custom_arguments(jsoncons::json_object_arg);
  invalid_custom_arguments["invalid"] = true;
  const RequestHandle invalid_custom = client.callTool(
      "test_custom_input", jsonObject(invalid_custom_arguments));
  require(
      collector.waitForTerminal(invalid_custom, std::chrono::seconds(8)).type ==
          ClientEventType::RequestFailed,
      "malformed custom input request did not fail");
  require(
      collector.typeCount(ClientEventType::CustomRequest) == custom_event_count,
      "malformed input request emitted CustomRequest");
}

void runNotificationChecks(
    MCPClient &client,
    EventCollector &collector) {  // Progress and generic notification events
                                  // are delivered independently of
  // the terminal result callback.
  jsoncons::json progress_args(jsoncons::json_object_arg);
  progress_args["steps"] = 3;
  progress_args["delayMs"] = 5;
  jsoncons::json progress_params(jsoncons::json_object_arg);
  progress_params["name"] = "test_progress";
  progress_params["arguments"] = progress_args;
  progress_params["_meta"]["progressToken"] = "event_progress";
  const RequestHandle progress =
      client.call("tools/call", jsonObject(progress_params), nullptr, 8.0);
  const ClientEvent progress_event = collector.waitForType(
      ClientEventType::Progress, progress, std::chrono::seconds(8));
  require(NotificationEventHelper::progress(progress_event).has_value(),
          "notification helper missing progress");
  require(NotificationEventHelper::progressToken(progress_event).has_value(),
          "notification helper missing progress token");
  require(collector.waitForTerminal(progress, std::chrono::seconds(8)).type ==
              ClientEventType::RequestCompleted,
          "progress tool did not complete");

  jsoncons::json notification_args(jsoncons::json_object_arg);
  notification_args["tag"] = "event";
  jsoncons::json notification_params(jsoncons::json_object_arg);
  notification_params["name"] = "test_tool_send_notification";
  notification_params["arguments"] = notification_args;
  notification_params["_meta"]["progressToken"] = "event_notification";
  const RequestHandle notification =
      client.call("tools/call", jsonObject(notification_params));
  require(
      collector.waitForTerminal(notification, std::chrono::seconds(8)).type ==
          ClientEventType::RequestCompleted,
      "notification tool failed");
  require(collector.sawGenericMethod("notifications/test/tool"),
          "generic notification event missing");

  // Long-lived subscription notifications preserve the listen request's
  // handle and application correlation pointer.
  int subscription_context = 55;
  CppMcp::SubscriptionFilter filter;
  filter.toolsListChanged = true;
  const RequestHandle subscription =
      client.listen(filter, &subscription_context, 30.0);
  ClientEvent subscription_started =
      collector.waitForType(ClientEventType::SubscriptionStarted, subscription,
                            std::chrono::seconds(8));
  require(
      NotificationEventHelper::subscriptionId(subscription_started).has_value(),
      "notification helper missing subscription id");
  require(
      NotificationEventHelper::acceptedFilter(subscription_started).has_value(),
      "notification helper missing accepted filter");
  require(subscription_started.userData == &subscription_context,
          "subscription acknowledgement lost userData");
  const std::optional<CppMcp::SubscriptionFilter> accepted_filter =
      NotificationEventHelper::acceptedFilter(subscription_started);
  require(accepted_filter.has_value() &&
              accepted_filter->toolsListChanged.value_or(false),
          "subscription acknowledgement did not echo accepted filter");
  require(
      NotificationEventHelper::subscriptionId(subscription_started).has_value(),
      "subscription acknowledgement missing subscriptionId");

  jsoncons::json mutation(jsoncons::json_object_arg);
  mutation["kind"] = "tool";
  mutation["op"] = "add";
  mutation["id"] = "event";
  require(collector
                  .waitForTerminal(client.callTool("test_registry_mutate",
                                                   jsonObject(mutation)),
                                   std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "registry mutation failed");
  ClientEvent list_changed = collector.waitForType(
      ClientEventType::ToolsListChanged, subscription, std::chrono::seconds(8));
  require(list_changed.userData == &subscription_context,
          "list-changed event lost subscription userData");
  require(client.cancel(subscription), "subscription cancellation failed");
  require(
      collector.waitForTerminal(subscription, std::chrono::seconds(8)).type ==
          ClientEventType::RequestCancelled,
      "subscription did not terminate with cancellation");
  require(!client.cancel(subscription),
          "completed subscription cancellation should be rejected");
  require(collector.terminalCount(subscription) == 1,
          "subscription emitted more than one terminal event");
}

void runFailureChecks(
    MCPClient &client,
    EventCollector
        &collector) {  // JSON-RPC failures are terminal asynchronous events.
  const RequestHandle failure = client.call("com.example/notFound");
  require(collector.waitForTerminal(failure, std::chrono::seconds(8)).type ==
              ClientEventType::RequestFailed,
          "unknown method did not emit RequestFailed");

  // Per-request timeout is asynchronous and distinct from cancellation.
  jsoncons::json timeout_args(jsoncons::json_object_arg);
  timeout_args["totalMs"] = 2000;
  timeout_args["tickMs"] = 25;
  timeout_args["emitProgress"] = false;
  const RequestHandle timed_out = client.callTool(
      "test_cancellable_sleep", jsonObject(timeout_args), nullptr, 0.05);
  require(collector.waitForTerminal(timed_out, std::chrono::seconds(8)).type ==
              ClientEventType::RequestTimedOut,
          "slow request did not emit RequestTimedOut");

  // Cancellation is terminal and retains request correlation.
  int cancel_context = 44;
  jsoncons::json cancel_args(jsoncons::json_object_arg);
  cancel_args["totalMs"] = 2000;
  cancel_args["tickMs"] = 25;
  cancel_args["emitProgress"] = false;
  const RequestHandle cancelled = client.callTool(
      "test_cancellable_sleep", jsonObject(cancel_args), &cancel_context, 8.0);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  require(client.cancel(cancelled), "cancel rejected active request");
  ClientEvent cancelled_event =
      collector.waitForTerminal(cancelled, std::chrono::seconds(8));
  require(cancelled_event.type == ClientEventType::RequestCancelled,
          "cancel did not emit RequestCancelled");
  require(cancelled_event.userData == &cancel_context,
          "cancel event lost userData");
  require(!client.cancel(cancelled),
          "completed request cancellation should be rejected");
  require(collector.terminalCount(cancelled) == 1,
          "cancelled request emitted more than one terminal event");

  // The event executor is configured with several workers. Slow callbacks must
  // not serialize the transport or response state machine.
  require(collector.callbackThreadCount() >= 2,
          "event callbacks were not dispatched concurrently");
}
void runSuite(MCPClient &client, EventCollector &collector,
              const std::atomic<RequestHandle> &callback_request) {
  runDiscoveryChecks(client, collector, callback_request);
  runSurfaceChecks(client, collector);
  runMrtrChecks(client, collector);
  runNotificationChecks(client, collector);
  runFailureChecks(client, collector);
}

void runRestartSuite(MCPClient &client, EventCollector &collector,
                     const std::atomic<RequestHandle> &callback_request) {
  jsoncons::json slow_arguments(jsoncons::json_object_arg);
  slow_arguments["totalMs"] = 5000;
  slow_arguments["tickMs"] = 25;
  slow_arguments["emitProgress"] = false;
  const RequestHandle slow_request =
      client.callTool("test_cancellable_sleep", jsonObject(slow_arguments));
  require(slow_request != 0, "restart test could not start slow request");

  const RequestHandle input_request = client.callTool("test_elicitation");
  const ClientEvent pending_input =
      collector.waitForType(ClientEventType::ElicitationRequest, input_request,
                            std::chrono::seconds(8));

  CppMcp::SubscriptionFilter filter;
  filter.toolsListChanged = true;
  const RequestHandle subscription = client.listen(filter);
  (void)collector.waitForType(ClientEventType::SubscriptionStarted,
                              subscription, std::chrono::seconds(8));

  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  client.stop();
  client.stop();

  for (const RequestHandle handle :
       {slow_request, input_request, subscription}) {
    require(collector.waitForTerminal(handle, std::chrono::seconds(2)).type ==
                ClientEventType::RequestCancelled,
            "stop did not cancel prior-run work");
    require(collector.terminalCount(handle) == 1,
            "prior-run work emitted multiple terminal events");
  }
  require(!client.provideInput(pending_input.inputHandle,
                               CppMcp::InputResponse{std::string("{}")}),
          "stale MRTR input survived stop");
  require(client.listTools() == 0, "client accepted a request while stopped");
  require(collector.typeCount(ClientEventType::Stopped) == 1,
          "first stop did not emit exactly one Stopped event");

  const std::size_t stopped_event_count = collector.eventCount();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  require(collector.eventCount() == stopped_event_count,
          "old callbacks arrived after stop returned");

  client.start();
  client.start();
  collector.waitForTypeCount(ClientEventType::Started, 2,
                             std::chrono::seconds(2));
  require(collector.typeCount(ClientEventType::Started) == 2,
          "repeated start emitted an extra Started event");
  const RequestHandle callback_handle = callback_request.load();
  require(callback_handle > subscription,
          "restart reused a request handle from the prior run");
  require(collector.waitForTerminal(callback_handle, std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "request issued by restarted Started callback did not complete");

  const RequestHandle restarted_request = client.listTools();
  require(restarted_request > callback_handle,
          "restarted request handle was not fresh");
  require(collector.waitForTerminal(restarted_request, std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "request after restart did not complete");
  require(!client.cancel(slow_request),
          "stale request handle affected restarted client");
  require(!client.provideInput(pending_input.inputHandle,
                               CppMcp::InputResponse{std::string("{}")}),
          "stale input handle affected restarted client");

  client.stop();
  client.stop();
  require(collector.typeCount(ClientEventType::Stopped) == 2,
          "second stop did not emit exactly one additional Stopped event");
}

ClientEvent pollTask(MCPClient &client, EventCollector &collector,
                     const std::string &task_id, const std::string &status) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(8);
  ClientEvent task_event;
  while (std::chrono::steady_clock::now() < deadline) {
    task_event = collector.waitForTerminal(client.getTask(task_id),
                                           std::chrono::seconds(2));
    if (TasksEventHelper::status(task_event) == status) {
      return task_event;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  require(false, "timed out polling task status " + status);
  return task_event;
}

void runTaskConvenienceChecks(ClientCreateInfo info) {
  EventCollector collector;
  info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
  info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
      std::string("{}");
  info.eventCallback = std::bind(collectFixtureEvent, &collector,
                                 std::placeholders::_1, std::placeholders::_2);

  MCPClient client(std::move(info));
  client.start();

  jsoncons::json sampling_arguments(jsoncons::json_object_arg);
  sampling_arguments["question"] = "task ping?";
  const ClientEvent created = collector.waitForTerminal(
      client.callTool("test_sampling", jsonObject(sampling_arguments)),
      std::chrono::seconds(8));
  require(TasksEventHelper::isTaskCreated(created),
          "task-capable tools/call did not create a task");
  const std::optional<std::string> task_id = TasksEventHelper::taskId(created);
  require(task_id.has_value(), "created task omitted taskId");

  const ClientEvent awaiting_input =
      pollTask(client, collector, *task_id, "input_required");
  const std::map<std::string, CppMcp::InputRequest> input_requests =
      TasksEventHelper::inputRequests(awaiting_input);
  const auto sampling_request = input_requests.find("q");
  require(sampling_request != input_requests.end() &&
              std::holds_alternative<CppMcp::CreateMessageRequest>(
                  sampling_request->second.value),
          "tasks/get did not expose the sampling request");

  CppMcp::CreateMessageResult sampled;
  sampled.role = CppMcp::MessageRole::Assistant;
  sampled.contents.push_back(CppMcp::SamplingContent::makeText("task pong"));
  sampled.model = "task-event-model";
  sampled.stopReason = "endTurn";
  std::map<std::string, CppMcp::InputResponse> input_responses;
  input_responses["q"] = CppMcp::InputResponse{std::move(sampled)};
  require(collector
                  .waitForTerminal(client.updateTask(*task_id, input_responses),
                                   std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "tasks/update convenience method failed");
  const ClientEvent completed =
      pollTask(client, collector, *task_id, "completed");
  require(TasksEventHelper::taskResultJsonObj(completed).has_value(),
          "completed tasks/get omitted the tool result");

  jsoncons::json sleep_arguments(jsoncons::json_object_arg);
  sleep_arguments["totalMs"] = 3000;
  sleep_arguments["tickMs"] = 25;
  sleep_arguments["emitProgress"] = false;
  const ClientEvent cancellable = collector.waitForTerminal(
      client.callTool("test_cancellable_sleep", jsonObject(sleep_arguments)),
      std::chrono::seconds(8));
  const std::optional<std::string> cancellable_id =
      TasksEventHelper::taskId(cancellable);
  require(cancellable_id.has_value(),
          "second task-capable call omitted taskId");
  require(collector
                  .waitForTerminal(client.cancelTask(*cancellable_id),
                                   std::chrono::seconds(8))
                  .type == ClientEventType::RequestCompleted,
          "tasks/cancel convenience method failed");
  (void)pollTask(client, collector, *cancellable_id, "cancelled");

  client.stop();
}

}  // namespace

bool runClientCoreTests();
bool runClientEventHelperTests();
bool runTypeModelTests();
jsoncons::json typedModelSchemaInstances();

int runClientFixture(int argc, char **argv) {
  Mode mode = Mode::Stdio;
  bool selftest = false;
  bool dump_typed_models = false;
  std::string server_bin;
  std::vector<std::string> server_extra_args;
  std::string url;
  std::string suite;

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--stdio") {
      mode = Mode::Stdio;
    } else if (argument == "--http") {
      mode = Mode::Http;
    } else if (argument == "--selftest") {
      selftest = true;
    } else if (argument == "--dump-typed-models") {
      dump_typed_models = true;
    } else if (argument == "--server-bin" && index + 1 < argc) {
      server_bin = argv[++index];
    } else if (argument == "--server-arg" && index + 1 < argc) {
      server_extra_args.push_back(argv[++index]);
    } else if (argument == "--url" && index + 1 < argc) {
      url = argv[++index];
    } else if (argument == "--suite" && index + 1 < argc) {
      suite = argv[++index];
    }
  }

  if (dump_typed_models) {
    require(runTypeModelTests(), "typed protocol model tests failed");
    std::cout << CppMcp::dumpCompact(typedModelSchemaInstances()) << '\n';
    return 0;
  }
  if (selftest) {
    require(runClientCoreTests(), "client core tests failed");
    require(runClientEventHelperTests(), "client event helper tests failed");
    require(runTypeModelTests(), "typed protocol model tests failed");
    return 0;
  }
  if (suite != "testMcpServer") {
    die("missing or unknown --suite");
  }
  require(runClientCoreTests(), "client core tests failed");
  require(runClientEventHelperTests(), "client event helper tests failed");
  require(runTypeModelTests(), "typed protocol model tests failed");

  EventCollector collector;
  std::atomic<RequestHandle> callback_request{0};
  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "testMcpClient";
  info.implementation.version = "2.0";
  info.capabilities.roots_jsonObj = std::string("{}");
  info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
  info.capabilities.elicitation = CppMcp::ClientElicitationCapabilities();
  info.capabilities.extensions_jsonObj["com.example/custom-request"] =
      std::string("{}");
  info.requestThreadCount = 8;
  info.eventThreadCount = 4;
  info.eventCallback =
      std::bind(handleFixtureEvent, &collector, &callback_request,
                std::placeholders::_1, std::placeholders::_2);

  if (mode == Mode::Stdio) {
    if (server_bin.empty()) {
      die("missing --server-bin for stdio");
    }
    info.transportKind = CppMcp::TransportKind::Stdio;
    info.command = {server_bin, "--stdio"};
    for (const std::string &argument : server_extra_args) {
      info.command.push_back(argument);
    }
  } else {
    if (url.empty()) {
      die("missing --url for http");
    }
    info.transportKind = CppMcp::TransportKind::StreamableHttp;
    info.serverUrl = url;
  }

  ClientCreateInfo task_info = info;
  MCPClient client(std::move(info));
  require(client.listTools() == 0, "client accepted a request before start");
  client.start();
  runSuite(client, collector, callback_request);
  runRestartSuite(client, collector, callback_request);
  runTaskConvenienceChecks(std::move(task_info));

  jsoncons::json summary(jsoncons::json_object_arg);
  summary["ok"] = true;
  summary["suite"] = suite;
  summary["transport"] = mode == Mode::Stdio ? "stdio" : "http";
  summary["callbackThreads"] = collector.callbackThreadCount();
  summary["samplingEvent"] =
      collector.sawType(ClientEventType::SamplingRequest);
  summary["elicitationEvent"] =
      collector.sawType(ClientEventType::ElicitationRequest);
  summary["rootsEvent"] = collector.sawType(ClientEventType::RootsRequest);
  summary["customRequestEvent"] =
      collector.sawType(ClientEventType::CustomRequest);
  summary["progressEvent"] = collector.sawType(ClientEventType::Progress);
  summary["genericNotificationEvent"] =
      collector.sawType(ClientEventType::GenericNotification);
  summary["toolsListChangedEvent"] =
      collector.sawType(ClientEventType::ToolsListChanged);
  summary["timeoutEvent"] = collector.sawType(ClientEventType::RequestTimedOut);
  summary["requestFailedEvent"] =
      collector.sawType(ClientEventType::RequestFailed);
  summary["startedCount"] = collector.typeCount(ClientEventType::Started);
  summary["stoppedCount"] = collector.typeCount(ClientEventType::Stopped);
  std::cout << CppMcp::dumpCompact(summary) << '\n';
  return 0;
}

}  // namespace CppMcpClient

int main(int argc, char **argv) {
  return CppMcpClient::runClientFixture(argc, argv);
}
