// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/MCPClient.h"
#include "client/helper/DiscoveryEventHelper.h"
#include "client/helper/InputRequestEventHelper.h"
#include "client/helper/ToolsEventHelper.h"
#include "common/MRTR.h"

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

class ConsoleApplication {
 public:
  ConsoleApplication(int argc, char **argv)
      : client_(makeCreateInfo(argc, argv, this)) {}

  void run() {
    client_.start();
    if (client_.discover() == 0) {
      finish(1, "The client did not start.");
    }

    std::unique_lock<std::mutex> lock(mutex_);
    while (!finished_) {
      condition_.wait(lock);
    }
    lock.unlock();
    client_.stop();
  }

  void onEvent(CppMcpClient::MCPClient &client,
               const CppMcpClient::ClientEvent &event) {
    using EventType = CppMcpClient::ClientEventType;

    switch (event.type) {
      case EventType::Started:
        std::cout << "Client started.\n";
        return;

      case EventType::Discovery:
        handleDiscovery(client, event);
        return;

      case EventType::RequestCompleted:
        handleCompleted(event);
        return;

      case EventType::SamplingRequest:
        provideSampling(client, event);
        return;

      case EventType::ElicitationRequest:
        provideElicitation(client, event);
        return;

      case EventType::RootsRequest:
        provideRoots(client, event);
        return;

      case EventType::CustomRequest:
        provideCustomInput(client, event);
        return;

      case EventType::Progress:
        std::cout << "Progress: " << event.data_jsonval << '\n';
        return;

      case EventType::ToolsListChanged:
        std::cout << "Tool list changed; refreshing.\n";
        client.listTools();
        return;

      case EventType::TransportError:
      case EventType::RequestFailed:
      case EventType::RequestTimedOut:
      case EventType::RequestCancelled:
        finish(1, "Client operation failed: " + event.data_jsonval);
        return;

      case EventType::Stopped:
      case EventType::PromptsListChanged:
      case EventType::ResourcesListChanged:
      case EventType::ResourceUpdated:
      case EventType::LogMessage:
      case EventType::TaskUpdated:
      case EventType::GenericNotification:
      case EventType::SubscriptionStarted:
        return;
    }
  }

  int exitCode() const { return exit_code_.load(); }

 private:
  static CppMcpClient::ClientCreateInfo makeCreateInfo(
      int argc, char **argv, ConsoleApplication *application) {
    CppMcpClient::ClientCreateInfo info;
    info.implementation.name = "tutorial-console-client";
    info.implementation.version = "1.0.0";
    info.capabilities.roots_jsonObj = std::string("{}");
    info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
    info.capabilities.elicitation = CppMcp::ClientElicitationCapabilities();
    info.capabilities.extensions_jsonObj["com.example/custom-request"] =
        std::string("{}");

    if (argc >= 3 && std::string(argv[1]) == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
      info.serverUrl = argv[2];
    } else if (argc >= 3 && std::string(argv[1]) == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
      for (int index = 2; index < argc; ++index) {
        info.command.emplace_back(argv[index]);
      }
    } else {
      std::cerr << "Usage:\n"
                << "  console_client --http http://127.0.0.1:8080/mcp\n"
                << "  console_client --stdio /path/to/server --stdio\n";
      std::exit(2);
    }

    info.eventCallback =
        std::bind(&ConsoleApplication::onEvent, application,
                  std::placeholders::_1, std::placeholders::_2);
    return info;
  }

  void handleDiscovery(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
    // Raw alternative: event.data_jsonval contains the complete discovery
    // response and can be parsed with the application's JSON library.
    std::cout << "Discovery response:\n" << event.data_jsonval << '\n';

    // DiscoveryEventHelper performs the standard response validation and
    // capability lookup that raw parsing would otherwise repeat.
    if (CppMcpClient::DiscoveryEventHelper::hasCapability(event, "tools")) {
      client.listTools();
      return;
    }
    finish(0, "The server has no Tools; discovery is complete.");
  }

  void handleCompleted(const CppMcpClient::ClientEvent &event) {
    if (event.method == "tools/list") {
      std::cout << "Tools:\n";
      // Raw alternative: parse event.data_jsonval, read result.tools, validate
      // each entry, and extract its name. ToolsEventHelper does that
      // atomically.
      for (const std::string &name :
           CppMcpClient::ToolsEventHelper::names(event)) {
        std::cout << "  " << name << '\n';
      }
      finish(0, "Finished.");
    }
  }

  static void provideSampling(CppMcpClient::MCPClient &client,
                              const CppMcpClient::ClientEvent &event) {
    // Raw alternative:
    // InputRequestEventHelper::paramsJsonObj(event) returns the serialized
    // params object for application parsing. sampling(event) additionally
    // validates it and returns the canonical typed request.
    const std::optional<CppMcp::CreateMessageRequest> request =
        CppMcpClient::InputRequestEventHelper::sampling(event);
    if (!request.has_value()) {
      client.rejectInput(event.inputHandle,
                         R"({"message":"bad sampling request"})");
      return;
    }
    CppMcp::CreateMessageResult result;
    result.role = CppMcp::MessageRole::Assistant;
    result.contents.push_back(CppMcp::SamplingContent::makeText(
        "This tutorial fixture does not call a real model."));
    result.model = "tutorial-placeholder";
    result.stopReason = "endTurn";
    client.provideInput(event.inputHandle,
                        CppMcp::InputResponse{std::move(result)});
  }

  static void provideElicitation(CppMcpClient::MCPClient &client,
                                 const CppMcpClient::ClientEvent &event) {
    // Use paramsJsonObj(event) for extension-style raw parsing; use
    // elicitation(event) for the validated standard MCP request.
    const std::optional<CppMcp::ElicitRequest> request =
        CppMcpClient::InputRequestEventHelper::elicitation(event);
    if (!request.has_value()) {
      return;
    }
    CppMcp::ElicitResult result;
    result.action = CppMcp::ElicitationAction::Decline;
    client.provideInput(event.inputHandle,
                        CppMcp::InputResponse{std::move(result)});
  }

  static void provideRoots(CppMcpClient::MCPClient &client,
                           const CppMcpClient::ClientEvent &event) {
    // requestJsonObj(event) exposes the raw request. roots(event) is the typed
    // alternative and rejects malformed standard fields.
    const std::optional<CppMcp::ListRootsRequest> request =
        CppMcpClient::InputRequestEventHelper::roots(event);
    if (!request.has_value()) {
      return;
    }
    client.provideInput(event.inputHandle,
                        CppMcp::InputResponse{CppMcp::ListRootsResult{}});
  }

  static void provideCustomInput(CppMcpClient::MCPClient &client,
                                 const CppMcpClient::ClientEvent &event) {
    client.provideInput(event.inputHandle,
                        CppMcp::InputResponse{R"({"supported":false})"});
  }

  void finish(int exit_code, std::string message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (finished_) {
      return;
    }
    exit_code_.store(exit_code);
    message_ = std::move(message);
    std::cout << message_ << '\n';
    finished_ = true;
    condition_.notify_all();
  }

  CppMcpClient::MCPClient client_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  bool finished_ = false;
  std::atomic<int> exit_code_{0};
  std::string message_;
};

}  // namespace

int main(int argc, char **argv) {
  ConsoleApplication app(argc, argv);
  app.run();
  return app.exitCode();
}
