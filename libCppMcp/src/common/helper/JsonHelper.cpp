// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/helper/JsonHelper.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTypesJson.h"

#include <cmath>
#include <limits>

namespace CppMcp {
namespace {

std::optional<jsoncons::json> parseObject(const std::string &object_jsonObj) {
  return jsonObjToJson(object_jsonObj);
}

const jsoncons::json *findObjectMember(const std::string &object_jsonObj,
                                       const std::string &name,
                                       std::optional<jsoncons::json> &parsed) {
  parsed = parseObject(object_jsonObj);
  return parsed.has_value() ? findMember(*parsed, name.c_str()) : nullptr;
}

}  // namespace

bool JsonHelper::hasMember(const std::string &object_jsonObj,
                           const std::string &name) {
  const std::optional<jsoncons::json> parsed = parseObject(object_jsonObj);
  return parsed.has_value() && findMember(*parsed, name.c_str()) != nullptr;
}

std::optional<std::string> JsonHelper::memberJsonVal(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  return value == nullptr ? std::nullopt
                          : std::optional<std::string>(jsonValFromJson(*value));
}

std::optional<std::string> JsonHelper::objectMemberJsonObj(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  return value == nullptr || !value->is_object()
             ? std::nullopt
             : std::optional<std::string>(jsonObjFromJson(*value));
}

std::optional<std::string> JsonHelper::stringMember(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  return value == nullptr || !value->is_string()
             ? std::nullopt
             : std::optional<std::string>(value->as<std::string>());
}

std::optional<std::int64_t> JsonHelper::signedIntegerMember(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  if (value == nullptr) {
    return std::nullopt;
  }
  if (value->is_int64()) {
    return value->as<std::int64_t>();
  }
  if (!value->is_uint64()) {
    return std::nullopt;
  }
  const std::uint64_t unsigned_value = value->as<std::uint64_t>();
  if (unsigned_value >
      static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>(unsigned_value);
}

std::optional<std::uint64_t> JsonHelper::unsignedIntegerMember(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  if (value == nullptr) {
    return std::nullopt;
  }
  if (value->is_uint64()) {
    return value->as<std::uint64_t>();
  }
  if (!value->is_int64()) {
    return std::nullopt;
  }
  const std::int64_t signed_value = value->as<std::int64_t>();
  return signed_value < 0 ? std::nullopt
                          : std::optional<std::uint64_t>(
                                static_cast<std::uint64_t>(signed_value));
}

std::optional<double> JsonHelper::numberMember(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  if (value == nullptr || !value->is_number()) {
    return std::nullopt;
  }
  const double number = value->as<double>();
  return std::isfinite(number) ? std::optional<double>(number) : std::nullopt;
}

std::optional<bool> JsonHelper::booleanMember(const std::string &object_jsonObj,
                                              const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *value = findObjectMember(object_jsonObj, name, parsed);
  return value == nullptr || !value->is_bool()
             ? std::nullopt
             : std::optional<bool>(value->as<bool>());
}

std::optional<std::vector<std::string>> JsonHelper::stringArrayMember(
    const std::string &object_jsonObj, const std::string &name) {
  std::optional<jsoncons::json> parsed;
  const jsoncons::json *array = findObjectMember(object_jsonObj, name, parsed);
  if (array == nullptr || !array->is_array()) {
    return std::nullopt;
  }
  std::vector<std::string> values;
  values.reserve(array->size());
  for (const jsoncons::json &value : array->array_range()) {
    if (!value.is_string()) {
      return std::nullopt;
    }
    values.push_back(value.as<std::string>());
  }
  return values;
}

}  // namespace CppMcp
