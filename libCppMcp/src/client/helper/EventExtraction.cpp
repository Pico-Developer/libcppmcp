// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/client/helper/EventExtraction.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include "common/MCPDefines.h"

#include <limits>

namespace CppMcpClient {
namespace EventExtraction {

std::optional<jsoncons::json> eventData(const ClientEvent &event) {
  return CppMcp::jsonValToJson(event.data_jsonval);
}

const jsoncons::json *objectMember(const jsoncons::json &object,
                                   const char *key) {
  const jsoncons::json *member = CppMcp::findMember(object, key);
  return member != nullptr && member->is_object() ? member : nullptr;
}

const jsoncons::json *arrayMember(const jsoncons::json &object,
                                  const char *key) {
  const jsoncons::json *member = CppMcp::findMember(object, key);
  return member != nullptr && member->is_array() ? member : nullptr;
}

std::optional<std::string> stringMember(const jsoncons::json &object,
                                        const char *key) {
  const jsoncons::json *member = CppMcp::findMember(object, key);
  if (member == nullptr || !member->is_string()) {
    return std::nullopt;
  }
  return member->as<std::string>();
}

std::optional<std::int64_t> integerMember(const jsoncons::json &object,
                                          const char *key) {
  const jsoncons::json *member = CppMcp::findMember(object, key);
  if (member == nullptr) {
    return std::nullopt;
  }
  if (member->is_int64()) {
    return member->as<std::int64_t>();
  }
  if (member->is_uint64()) {
    const std::uint64_t value = member->as<std::uint64_t>();
    if (value <=
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
      return static_cast<std::int64_t>(value);
    }
  }
  return std::nullopt;
}

std::optional<double> numberMember(const jsoncons::json &object,
                                   const char *key) {
  const jsoncons::json *member = CppMcp::findMember(object, key);
  if (member == nullptr || !member->is_number()) {
    return std::nullopt;
  }
  return member->as<double>();
}

std::vector<std::string> stringArray(const jsoncons::json *array) {
  std::vector<std::string> values;
  if (array == nullptr || !array->is_array()) {
    return values;
  }
  values.reserve(array->size());
  for (const jsoncons::json &value : array->array_range()) {
    if (value.is_string()) {
      values.push_back(value.as<std::string>());
    }
  }
  return values;
}

std::optional<jsoncons::json> responseResult(const ClientEvent &event) {
  const std::optional<jsoncons::json> data = eventData(event);
  if (!data.has_value() || !data->is_object()) {
    return std::nullopt;
  }
  const jsoncons::json *result = objectMember(*data, CppMcp::kKeyResult);
  return result == nullptr ? std::nullopt
                           : std::optional<jsoncons::json>(*result);
}

bool successfulMethod(const ClientEvent &event, const char *method) {
  return event.type == ClientEventType::RequestCompleted &&
         event.method == method;
}

}  // namespace EventExtraction
}  // namespace CppMcpClient
