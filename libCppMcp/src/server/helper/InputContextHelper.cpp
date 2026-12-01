// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/helper/InputContextHelper.h"

namespace CppMcpServer {

std::optional<std::string> InputContextHelper::responseJsonObj(
    const CppMcp::InputContext &context, const std::string &key) {
  const std::string *value = context.findInputResponseJsonObj(key);
  return value == nullptr ? std::nullopt : std::optional<std::string>(*value);
}

std::optional<CppMcp::CreateMessageResult> InputContextHelper::samplingResponse(
    const CppMcp::InputContext &context, const std::string &key) {
  const std::optional<std::string> value = responseJsonObj(context, key);
  return value.has_value() ? CppMcp::parseCreateMessageResult(*value)
                           : std::nullopt;
}

std::optional<CppMcp::ElicitResult> InputContextHelper::elicitationResponse(
    const CppMcp::InputContext &context, const std::string &key,
    const CppMcp::ElicitRequest &request) {
  const std::optional<std::string> value = responseJsonObj(context, key);
  return value.has_value() ? CppMcp::parseElicitResult(request, *value)
                           : std::nullopt;
}

std::optional<CppMcp::ListRootsResult> InputContextHelper::rootsResponse(
    const CppMcp::InputContext &context, const std::string &key) {
  const std::optional<std::string> value = responseJsonObj(context, key);
  return value.has_value() ? CppMcp::parseListRootsResult(*value)
                           : std::nullopt;
}

}  // namespace CppMcpServer
