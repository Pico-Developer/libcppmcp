// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/MCPServer.h"

/** Registers all Tool fixtures, including runtime registry mutation. */
void registerTestTools(CppMcpServer::MCPServer &server);

/** Registers all Resource and ResourceTemplate fixtures. */
void registerTestResources(CppMcpServer::MCPServer &server);

/** Registers all Prompt fixtures. */
void registerTestPrompts(CppMcpServer::MCPServer &server);

/** Registers all CompletionProvider fixtures. */
void registerTestCompletionProviders(CppMcpServer::MCPServer &server);

/** Registers extension JSON-RPC method fixtures. */
void registerTestMethodHandlers(CppMcpServer::MCPServer &server);

/** Runs transport-free server and request-state protection checks. */
int runServerSelfTests();

/** Runs transport-free public server helper checks. */
int runServerHelperTests();

/** Returns production-adapter server helper outputs for schema validation. */
std::string serverHelperSchemaInstances();
