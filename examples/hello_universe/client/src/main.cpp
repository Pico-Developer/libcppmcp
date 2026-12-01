// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
//
// "Hello Universe" client over Streamable HTTP. Connects to an already-running
// hello_universe_server, calls `say_hello_universe` with "World", and prints
// the reply. Uses the typed event helpers (DiscoveryEventHelper,
// ToolsEventHelper) instead of parsing raw JSON. Links only CppMcp.
#include "client/MCPClient.h"
#include "client/helper/DiscoveryEventHelper.h"
#include "client/helper/ToolsEventHelper.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

std::atomic_bool finished{false};

void onEvent(CppMcpClient::MCPClient &client,
             const CppMcpClient::ClientEvent &event) {
  using EventType = CppMcpClient::ClientEventType;
  switch (event.type) {
    case EventType::Discovery: {
      // DiscoveryEventHelper reads the server identity for us.
      const std::optional<std::string> server =
          CppMcpClient::DiscoveryEventHelper::serverName(event);
      std::cout << "Connected to " << server.value_or("<unknown>") << '\n';
      client.callTool("say_hello_universe", R"({"name":"World"})");
      return;
    }
    case EventType::RequestCompleted: {
      // ToolsEventHelper extracts the text content blocks.
      const std::vector<std::string> text =
          CppMcpClient::ToolsEventHelper::textContent(event);
      if (!text.empty()) {
        std::cout << text.front() << '\n';  // "Hello Universe World"
      }
      finished = true;
      return;
    }
    case EventType::RequestFailed:
    case EventType::RequestTimedOut:
    case EventType::TransportError:
      std::cerr << "Request failed: " << event.data_jsonval << '\n';
      finished = true;
      return;
    default:
      return;  // Other events are not needed by this minimal client.
  }
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::cerr << "Usage: hello_universe_client http://127.0.0.1:8080/mcp\n";
    return 2;
  }

  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "hello-universe-client";  // version defaults
  info.transportKind = CppMcp::TransportKind::StreamableHttp;
  info.serverUrl = argv[1];  // HTTP: connect to an already-running server.
  info.eventCallback = onEvent;

  CppMcpClient::MCPClient client(info);

  client.start();
  client.discover();

  // Wait for the event callback (on a client thread) to signal completion.
  while (!finished) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  client.stop();
  return 0;
}
