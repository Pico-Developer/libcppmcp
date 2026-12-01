// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "private/common/MCPJson.h"

#include "client/ClientEvent.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpClient {
namespace EventExtraction {

std::optional<jsoncons::json> eventData(const ClientEvent &event);
const jsoncons::json *objectMember(const jsoncons::json &object,
                                   const char *key);
const jsoncons::json *arrayMember(const jsoncons::json &object,
                                  const char *key);
std::optional<std::string> stringMember(const jsoncons::json &object,
                                        const char *key);
std::optional<std::int64_t> integerMember(const jsoncons::json &object,
                                          const char *key);
std::optional<double> numberMember(const jsoncons::json &object,
                                   const char *key);
std::vector<std::string> stringArray(const jsoncons::json *array);
std::optional<jsoncons::json> responseResult(const ClientEvent &event);
bool successfulMethod(const ClientEvent &event, const char *method);

}  // namespace EventExtraction
}  // namespace CppMcpClient
