// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"

#include <cctype>
#include <utility>

namespace CppMcp {

namespace {

bool isUriCharacter(unsigned char character) {
  if (std::isalnum(character)) {
    return true;
  }
  switch (character) {
    case '-':
    case '.':
    case '_':
    case '~':
    case ':':
    case '/':
    case '?':
    case '#':
    case '[':
    case ']':
    case '@':
    case '!':
    case '$':
    case '&':
    case '\'':
    case '(':
    case ')':
    case '*':
    case '+':
    case ',':
    case ';':
    case '=':
    case '%':
      return true;
    default:
      return false;
  }
}

bool isHexDigit(char character) {
  return std::isxdigit(static_cast<unsigned char>(character)) != 0;
}

bool consumePercentEncoded(const std::string &value,
                           std::string::size_type &index) {
  if (index + 2 >= value.size() || !isHexDigit(value[index + 1]) ||
      !isHexDigit(value[index + 2])) {
    return false;
  }
  index += 2;
  return true;
}

bool consumeUtf8CodePoint(const std::string &value,
                          std::string::size_type &index,
                          std::uint32_t &code_point) {
  const unsigned char first = static_cast<unsigned char>(value[index]);
  std::size_t length = 0;
  std::uint32_t minimum = 0;
  if ((first & 0xe0) == 0xc0) {
    length = 2;
    minimum = 0x80;
    code_point = first & 0x1f;
  } else if ((first & 0xf0) == 0xe0) {
    length = 3;
    minimum = 0x800;
    code_point = first & 0x0f;
  } else if ((first & 0xf8) == 0xf0) {
    length = 4;
    minimum = 0x10000;
    code_point = first & 0x07;
  } else {
    return false;
  }
  if (length > value.size() - index) {
    return false;
  }
  for (std::size_t offset = 1; offset < length; ++offset) {
    const unsigned char continuation =
        static_cast<unsigned char>(value[index + offset]);
    if ((continuation & 0xc0) != 0x80) {
      return false;
    }
    code_point = (code_point << 6) | (continuation & 0x3f);
  }
  if (code_point < minimum || code_point > 0x10ffff ||
      (code_point >= 0xd800 && code_point <= 0xdfff)) {
    return false;
  }
  index += length - 1;
  return true;
}

bool isUriTemplateUnicodeLiteral(std::uint32_t code_point) {
  const bool ucschar = (code_point >= 0x00a0 && code_point <= 0xd7ff) ||
                       (code_point >= 0xf900 && code_point <= 0xfdcf) ||
                       (code_point >= 0xfdf0 && code_point <= 0xffef) ||
                       (code_point >= 0x10000 && code_point <= 0x1fffd) ||
                       (code_point >= 0x20000 && code_point <= 0x2fffd) ||
                       (code_point >= 0x30000 && code_point <= 0x3fffd) ||
                       (code_point >= 0x40000 && code_point <= 0x4fffd) ||
                       (code_point >= 0x50000 && code_point <= 0x5fffd) ||
                       (code_point >= 0x60000 && code_point <= 0x6fffd) ||
                       (code_point >= 0x70000 && code_point <= 0x7fffd) ||
                       (code_point >= 0x80000 && code_point <= 0x8fffd) ||
                       (code_point >= 0x90000 && code_point <= 0x9fffd) ||
                       (code_point >= 0xa0000 && code_point <= 0xafffd) ||
                       (code_point >= 0xb0000 && code_point <= 0xbfffd) ||
                       (code_point >= 0xc0000 && code_point <= 0xcfffd) ||
                       (code_point >= 0xd0000 && code_point <= 0xdfffd) ||
                       (code_point >= 0xe1000 && code_point <= 0xefffd);
  const bool iprivate = (code_point >= 0xe000 && code_point <= 0xf8ff) ||
                        (code_point >= 0xf0000 && code_point <= 0xffffd) ||
                        (code_point >= 0x100000 && code_point <= 0x10fffd);
  return ucschar || iprivate;
}

bool isUriTemplateAsciiLiteral(unsigned char character) {
  return character == 0x21 || (character >= 0x23 && character <= 0x24) ||
         character == 0x26 || (character >= 0x28 && character <= 0x3b) ||
         character == 0x3d || (character >= 0x3f && character <= 0x5b) ||
         character == 0x5d || character == 0x5f ||
         (character >= 0x61 && character <= 0x7a) || character == 0x7e;
}

bool isVariableCharacter(char character) {
  return (character >= 'A' && character <= 'Z') ||
         (character >= 'a' && character <= 'z') ||
         (character >= '0' && character <= '9') || character == '_';
}

bool isValidVariableName(const std::string &value) {
  if (value.empty()) {
    return false;
  }
  bool segment_has_character = false;
  for (std::string::size_type index = 0; index < value.size(); ++index) {
    const char character = value[index];
    if (character == '.') {
      if (!segment_has_character) {
        return false;
      }
      segment_has_character = false;
      continue;
    }
    if (character == '%') {
      if (!consumePercentEncoded(value, index)) {
        return false;
      }
      segment_has_character = true;
      continue;
    }
    if (!isVariableCharacter(character)) {
      return false;
    }
    segment_has_character = true;
  }
  return segment_has_character;
}

bool isValidVariableSpec(const std::string &value) {
  if (value.empty()) {
    return false;
  }
  if (value.back() == '*') {
    return isValidVariableName(value.substr(0, value.size() - 1));
  }

  const std::string::size_type colon = value.rfind(':');
  if (colon == std::string::npos) {
    return isValidVariableName(value);
  }
  const std::string prefix = value.substr(colon + 1);
  if (prefix.empty() || prefix.size() > 4 || prefix.front() == '0') {
    return false;
  }
  for (const char character : prefix) {
    if (character < '0' || character > '9') {
      return false;
    }
  }
  return isValidVariableName(value.substr(0, colon));
}

bool isValidUriTemplateExpression(const std::string &expression) {
  if (expression.empty()) {
    return false;
  }
  std::string::size_type start = 0;
  if (expression.front() == '+' || expression.front() == '#' ||
      expression.front() == '.' || expression.front() == '/' ||
      expression.front() == ';' || expression.front() == '?' ||
      expression.front() == '&') {
    start = 1;
  }
  if (start == expression.size()) {
    return false;
  }
  while (start < expression.size()) {
    const std::string::size_type comma = expression.find(',', start);
    const std::string variable = expression.substr(
        start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!isValidVariableSpec(variable)) {
      return false;
    }
    if (comma == std::string::npos) {
      return true;
    }
    start = comma + 1;
  }
  return false;
}

}  // namespace

std::optional<jsoncons::json> parseJson(const std::string &text) {
  try {
    return jsoncons::json::parse(text);
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

std::string dumpCompact(const jsoncons::json &value) {
  return value.to_string();
}

bool isValidUri(const std::string &value) {
  if (value.empty() ||
      !std::isalpha(static_cast<unsigned char>(value.front()))) {
    return false;
  }

  const std::string::size_type colon = value.find(':');
  if (colon == std::string::npos || colon == 0) {
    return false;
  }
  for (std::string::size_type index = 1; index < colon; ++index) {
    const unsigned char character = static_cast<unsigned char>(value[index]);
    if (!std::isalnum(character) && character != '+' && character != '-' &&
        character != '.') {
      return false;
    }
  }

  bool saw_fragment = false;
  for (std::string::size_type index = colon + 1; index < value.size();
       ++index) {
    const unsigned char character = static_cast<unsigned char>(value[index]);
    if (character > 0x7f || !isUriCharacter(character)) {
      return false;
    }
    if (character == '#') {
      if (saw_fragment) {
        return false;
      }
      saw_fragment = true;
    }
    if (character == '%') {
      if (!consumePercentEncoded(value, index)) {
        return false;
      }
    }
  }
  return true;
}

bool isValidUriTemplate(const std::string &value) {
  for (std::string::size_type index = 0; index < value.size(); ++index) {
    const unsigned char character = static_cast<unsigned char>(value[index]);
    if (character == '{') {
      const std::string::size_type close = value.find('}', index + 1);
      if (close == std::string::npos ||
          !isValidUriTemplateExpression(
              value.substr(index + 1, close - index - 1))) {
        return false;
      }
      index = close;
      continue;
    }
    if (character == '}') {
      return false;
    }
    if (character == '%') {
      if (!consumePercentEncoded(value, index)) {
        return false;
      }
      continue;
    }
    if (character < 0x80) {
      if (!isUriTemplateAsciiLiteral(character)) {
        return false;
      }
      continue;
    }
    std::uint32_t code_point = 0;
    if (!consumeUtf8CodePoint(value, index, code_point) ||
        !isUriTemplateUnicodeLiteral(code_point)) {
      return false;
    }
  }
  return true;
}

bool isValidMetaKey(const std::string &key) {
  const auto is_alpha = [](char character) {
    return (character >= 'A' && character <= 'Z') ||
           (character >= 'a' && character <= 'z');
  };
  const auto is_alnum = [is_alpha](char character) {
    return is_alpha(character) || (character >= '0' && character <= '9');
  };

  std::string name = key;
  const std::string::size_type slash = key.rfind('/');
  if (slash != std::string::npos) {
    const std::string prefix = key.substr(0, slash);
    if (prefix.empty()) {
      return false;
    }
    std::string::size_type start = 0;
    while (true) {
      const std::string::size_type dot = prefix.find('.', start);
      const std::string label = prefix.substr(
          start, dot == std::string::npos ? std::string::npos : dot - start);
      if (label.empty() || !is_alpha(label.front()) ||
          !is_alnum(label.back())) {
        return false;
      }
      for (const char character : label) {
        if (!is_alnum(character) && character != '-') {
          return false;
        }
      }
      if (dot == std::string::npos) {
        break;
      }
      start = dot + 1;
    }
    name = key.substr(slash + 1);
  }

  if (name.empty()) {
    return true;
  }
  if (!is_alnum(name.front()) || !is_alnum(name.back())) {
    return false;
  }
  for (const char character : name) {
    if (!is_alnum(character) && character != '-' && character != '_' &&
        character != '.') {
      return false;
    }
  }
  return true;
}

const jsoncons::json *findMember(const jsoncons::json &object,
                                 const char *key) {
  if (!object.is_object()) {
    return nullptr;
  }
  auto it = object.find(key);
  if (it == object.object_range().end()) {
    return nullptr;
  }
  return &it->value();
}

std::string getStringOr(const jsoncons::json &object, const char *key,
                        const std::string &fallback) {
  const jsoncons::json *member = findMember(object, key);
  if (member == nullptr || !member->is_string()) {
    return fallback;
  }
  return member->as<std::string>();
}

int jsonValueToIntOr(const jsoncons::json &value, int fallback, int min_value,
                     int max_value) {
  if (min_value > max_value) {
    return fallback;
  }
  if (value.is_int64()) {
    const auto raw = value.as<std::int64_t>();
    if (raw < static_cast<std::int64_t>(min_value)) {
      return min_value;
    }
    if (raw > static_cast<std::int64_t>(max_value)) {
      return max_value;
    }
    return static_cast<int>(raw);
  }
  if (value.is_uint64()) {
    const auto raw = value.as<std::uint64_t>();
    if (max_value < 0) {
      return max_value;
    }
    if (raw > static_cast<std::uint64_t>(max_value)) {
      return max_value;
    }
    return static_cast<int>(raw);
  }
  return fallback;
}

jsoncons::json getMemberOr(const jsoncons::json &object, const char *key,
                           const jsoncons::json &fallback) {
  const jsoncons::json *member = findMember(object, key);
  return member == nullptr ? fallback : *member;
}

jsoncons::json getObjectMemberOr(const jsoncons::json &object, const char *key,
                                 const jsoncons::json &fallback) {
  const jsoncons::json *member = findMember(object, key);
  return member == nullptr || !member->is_object() ? fallback : *member;
}

bool isJsonRpcId(const jsoncons::json &id) {
  return id.is_string() || id.is_int64() || id.is_uint64();
}

bool isProgressToken(const jsoncons::json &token) {
  return token.is_string() || token.is_int64() || token.is_uint64();
}

bool isValidJsonRpcResponse(const jsoncons::json &value) {
  if (!value.is_object()) {
    return false;
  }
  if (value.get_value_or<std::string>("jsonrpc", std::string()) != "2.0") {
    return false;
  }
  if (!value.contains("id") || !isJsonRpcId(value["id"]) ||
      value.contains("method")) {
    return false;
  }
  const bool has_result = value.contains("result");
  const bool has_error = value.contains("error");
  if (has_result == has_error) {
    return false;
  }
  if (has_result) {
    return value["result"].is_object();
  }
  const jsoncons::json &error = value["error"];
  return error.is_object() && error.contains("code") &&
         (error["code"].is_int64() || error["code"].is_uint64()) &&
         error.contains("message") && error["message"].is_string();
}

bool isValidJsonRpcNotification(const jsoncons::json &value) {
  if (!value.is_object() ||
      value.get_value_or<std::string>("jsonrpc", std::string()) != "2.0" ||
      value.contains("id") || value.contains("result") ||
      value.contains("error") || !value.contains("method") ||
      !value["method"].is_string()) {
    return false;
  }
  return !value.contains("params") || value["params"].is_object();
}

std::string jsonRpcIdToString(const jsoncons::json &id) {
  if (id.is_string()) {
    return id.as<std::string>();
  }
  if (id.is_uint64()) {
    return std::to_string(id.as<std::uint64_t>());
  }
  if (id.is_int64()) {
    return std::to_string(id.as<std::int64_t>());
  }
  return {};
}

std::string jsonRpcIdToKey(const jsoncons::json &id) {
  if (id.is_string()) {
    return std::string("s:") + id.as<std::string>();
  }
  if (id.is_uint64()) {
    return std::string("u:") + std::to_string(id.as<std::uint64_t>());
  }
  if (id.is_int64()) {
    return std::string("i:") + std::to_string(id.as<std::int64_t>());
  }
  return {};
}

}  // namespace CppMcp
