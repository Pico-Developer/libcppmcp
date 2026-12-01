// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
//
// Smallest possible MCP client: launches the hello server over stdio,
// discovers it, calls `say_hello` with "World", prints the reply, and exits.
// Links only CppMcp (no JSON library) -- it uses the typed event helpers.
#include "client/MCPClient.h"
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
    case EventType::Discovery:
      // Connected: so next call the Tool say_hello
      client.callTool("say_hello", R"({"name":"World"})");
      return;
    case EventType::RequestCompleted: {
      // The reply text is the Tool's content; print the first block.
      const std::vector<std::string> text =
          CppMcpClient::ToolsEventHelper::textContent(event);
      if (!text.empty()) {
        std::cout << text.front() << '\n';  // "Hello World"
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
    std::cerr << "Usage: hello_client /path/to/hello_server\n";
    return 2;
  }

  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "hello-client";  // version defaults to 0.0.1
  info.transportKind = CppMcp::TransportKind::Stdio;
  info.command = {argv[1]};  // The client launches the server process.
  info.eventCallback = onEvent;

  CppMcpClient::MCPClient myClient(info);

  myClient.start();
  myClient.discover();

  // Wait for the event callback (on a client thread) to signal completion.
  while (!finished) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  myClient.stop();

  return 0;
}
