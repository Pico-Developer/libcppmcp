// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "common/MCPTypes.h"

#include <string>

std::string testJsonCompact(const jsoncons::json &value);
std::string testJsonObject(const jsoncons::json &value);
jsoncons::json testParseJsonObject(const std::string &value);
std::string testInflightKey(const std::string &stream_key,
                            const CppMcp::RequestId &request_id);
int testGetInt(const jsoncons::json &value, int fallback);
CppMcp::CallToolResult testToolOk(
    const jsoncons::json &structured,
    const std::string &text_override = std::string());
CppMcp::CallToolResult testToolError(const jsoncons::json &structured,
                                     const std::string &text);
CppMcp::ReadResourceResult testTextResourceResult(
    std::string uri, std::string text,
    std::optional<std::string> mime_type = std::nullopt,
    CppMcp::CacheScope cache_scope = CppMcp::CacheScope::Private);
