// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/ResourceProvider.h"

#include <utility>

namespace CppMcpServer {

ResourceProvider::ResourceProvider(Params params)
    : RpcBase(std::move(params)) {}

ResourceProvider::~ResourceProvider() = default;

}  // namespace CppMcpServer
