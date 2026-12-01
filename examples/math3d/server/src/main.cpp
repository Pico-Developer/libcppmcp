// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/MCPServer.h"

#include "AddNumbersTool.h"
#include "MultiplyLargeMatricesTool.h"
#include "MultiplyMatrices4x4Tool.h"
#include "MultiplyNumbersTool.h"
#include "PortraitResource.h"
#include "TransformVectorTool.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

namespace {

CppMcpServer::ServerCreateInfo makeServerInfo(int argc, char **argv) {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "math3d-server";
  info.implementation.version = "1.0.0";
  info.implementation.title = "3D Math Server";
  info.implementation.description =
      "Sample MCP server for scalar arithmetic, transformation vectors, and "
      "matrix products.";
  info.instructions =
      "Use add_numbers or multiply_numbers for a quick connection test. Use "
      "multiply_matrices_4x4 and transform_vector for common 3D math. Use "
      "matrix_multiply for larger dense matrices; it requires the MCP tasks "
      "extension and returns a taskId to poll.";

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
    } else if (argument == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
    } else if (argument == "--port" && index + 1 < argc) {
      info.port = std::atoi(argv[++index]);
    } else {
      std::cerr << "Usage: math3d_server [--stdio] [--http --port PORT]\n";
      std::exit(2);
    }
  }
  return info;
}

}  // namespace

/**
 * @brief Runs the 3D math MCP server over stdio or Streamable HTTP.
 *
 * The server exposes four inline math tools, one task-required large-matrix
 * tool, and a bundled JPEG Resource.
 */
int main(int argc, char **argv) {
  CppMcpServer::MCPServer server(makeServerInfo(argc, argv));
  server.registerObject(
      std::make_shared<Math3DServerExample::AddNumbersTool>());
  server.registerObject(
      std::make_shared<Math3DServerExample::MultiplyNumbersTool>());
  server.registerObject(
      std::make_shared<Math3DServerExample::MultiplyMatrices4x4Tool>());
  server.registerObject(
      std::make_shared<Math3DServerExample::TransformVectorTool>());
  server.registerObject(
      std::make_shared<Math3DServerExample::MultiplyLargeMatricesTool>());

  const std::filesystem::path portrait =
      Math3DServerExample::bundledResourceDirectory(argv[0]) / "praveen.jpeg";
  if (!std::filesystem::is_regular_file(portrait)) {
    std::cerr << "Bundled resource is missing: " << portrait << '\n';
    return 1;
  }
  server.registerObject(
      std::make_shared<Math3DServerExample::PortraitResource>(portrait));

  server.start();
  return 0;
}
