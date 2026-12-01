// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPHttpHeaders.h"

#include "common/MCPDefines.h"

#include <cctype>
#include <cstdint>
#include <set>

namespace CppMcp {

std::string asciiLower(std::string s) {
  for (char &ch : s) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return s;
}

bool asciiIEquals(const std::string &a, const std::string &b) {
  return asciiLower(a) == asciiLower(b);
}

bool asciiStartsWithI(const std::string &value, const std::string &prefix) {
  if (value.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(value[i])) !=
        std::tolower(static_cast<unsigned char>(prefix[i]))) {
      return false;
    }
  }
  return true;
}

static bool isHttpTokenChar(unsigned char ch) {
  if (std::isalnum(ch)) {
    return true;
  }
  switch (ch) {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
      return true;
    default:
      return false;
  }
}

bool isValidHttpFieldNameToken(const std::string &s) {
  if (s.empty()) {
    return false;
  }
  for (char character : s) {
    const unsigned char ch = static_cast<unsigned char>(character);
    if (!isHttpTokenChar(ch)) {
      return false;
    }
  }
  return true;
}

static bool rawHeaderValueIsValid(const std::string &raw) {
  for (char character : raw) {
    const unsigned char ch = static_cast<unsigned char>(character);
    if (ch == '\t') {
      continue;
    }
    if (ch < 0x20 || ch >= 0x7f) {
      return false;
    }
  }
  return true;
}

// Decodes the body of a `=?base64?...?=` sentinel. The wire format is STANDARD
// base64 (RFC 4648 §4), but some HTTP stacks (notably POCO's request parser)
// strip trailing `=` padding from header values before application code sees
// them. To stay interoperable with spec-compliant senders (which include
// padding) while tolerating padding-stripping intermediaries, re-pad to a
// multiple of 4 before decoding.
static bool decodeSentinelBase64(const std::string &body, std::string &out) {
  std::string padded = body;
  switch (padded.size() % 4) {
    case 0:
      break;
    case 2:
      padded += "==";
      break;
    case 3:
      padded += "=";
      break;
    default:
      return false;  // length 1 mod 4 is impossible for valid base64
  }
  return base64Decode(padded, out);
}

std::string encodeMcpRoutingHeaderValue(const std::string &value) {
  // SEP-2243 Value Encoding: when a value cannot be represented as a plain,
  // header-safe ASCII string, carry it as `=?base64?<STANDARD-base64>?=`. The
  // sentinel body uses standard base64 (RFC 4648 §4, `+`/`/`, `=` padding) --
  // NOT base64url -- to interoperate with spec-compliant peers and proxies.
  //
  // Encode when: empty, the value matches the sentinel pattern (to avoid
  // ambiguity), it has leading/trailing whitespace, or it contains any
  // character outside the safe visible-ASCII range. Interior spaces/tabs are
  // legal HTTP field-value characters and do not by themselves force encoding.
  bool needs_encoding =
      value.empty() ||
      (value.rfind("=?base64?", 0) == 0 && value.size() >= 11 &&
       value.compare(value.size() - 2, 2, "?=") == 0);
  if (!needs_encoding && !value.empty()) {
    const unsigned char front = static_cast<unsigned char>(value.front());
    const unsigned char back = static_cast<unsigned char>(value.back());
    if (front == ' ' || front == '\t' || back == ' ' || back == '\t') {
      needs_encoding = true;
    }
  }
  if (!needs_encoding) {
    for (char character : value) {
      const unsigned char ch = static_cast<unsigned char>(character);
      // Control chars (incl. CR/LF) and non-ASCII must be encoded. Space (0x20)
      // and tab are allowed in interior positions (handled above for edges).
      if (ch < 0x20 || ch == 0x7f || ch >= 0x80) {
        needs_encoding = true;
        break;
      }
    }
  }
  if (!needs_encoding) {
    return value;
  }
  return "=?base64?" + base64Encode(value) + "?=";
}

std::optional<std::string> decodeMcpRoutingHeaderValue(const std::string &raw) {
  // The SEP-2243 sentinel is `=?base64?<standard-base64>?=`. Intermediaries
  // (including POCO's own header parser) may strip the literal `=` characters
  // from a header value, leaving the prefix as `?base64?` or `base64?` and the
  // suffix as `?` instead of `?=`. Detect the marker tolerantly, extract the
  // body, and decode it as standard base64 (re-padding as needed).
  static const std::string kMarker = "base64?";
  const std::string::size_type marker = raw.find(kMarker);
  const bool has_prefix_marker =
      marker != std::string::npos
      // Only the sentinel forms begin with `=?base64?`, `?base64?`, or
      // `base64?`; require the marker at (or near) the start so ordinary values
      // that merely contain "base64?" are not misread.
      && marker <= 2;
  const bool ends_with_sentinel =
      (raw.size() >= 2 && raw.compare(raw.size() - 2, 2, "?=") == 0) ||
      (!raw.empty() && raw.back() == '?');
  if (has_prefix_marker && ends_with_sentinel) {
    const std::string::size_type body_start = marker + kMarker.size();
    std::string::size_type body_end = raw.size();
    if (raw.compare(raw.size() - 2, 2, "?=") == 0) {
      body_end = raw.size() - 2;
    } else if (raw.back() == '?') {
      body_end = raw.size() - 1;
    }
    if (body_end < body_start) {
      return std::nullopt;
    }
    const std::string body = raw.substr(body_start, body_end - body_start);
    std::string decoded;
    if (decodeSentinelBase64(body, decoded)) {
      return decoded;
    }
    return std::nullopt;
  }
  if (!rawHeaderValueIsValid(raw)) {
    return std::nullopt;
  }
  return raw;
}

std::string mcpMessageProtocolVersion(const jsoncons::json &message,
                                      const std::string &fallback) {
  const jsoncons::json *params =
      CppMcp::findMember(message, CppMcp::kKeyParams);
  if (params == nullptr || !params->is_object()) {
    return fallback;
  }
  const jsoncons::json *meta = CppMcp::findMember(*params, CppMcp::kKeyMeta);
  return meta != nullptr && meta->is_object()
             ? CppMcp::getStringOr(*meta, CppMcp::kMetaProtocolVersion,
                                   fallback)
             : fallback;
}

bool mcpMethodRequiresRoutingName(const std::string &method) {
  return method == CppMcp::toString(CppMcp::MethodNames::ToolsCall) ||
         method == CppMcp::toString(CppMcp::MethodNames::PromptsGet) ||
         method == CppMcp::toString(CppMcp::MethodNames::ResourcesRead) ||
         method == CppMcp::toString(CppMcp::MethodNames::TasksGet) ||
         method == CppMcp::toString(CppMcp::MethodNames::TasksUpdate) ||
         method == CppMcp::toString(CppMcp::MethodNames::TasksCancel);
}

std::string mcpMessageRoutingName(const jsoncons::json &message) {
  const jsoncons::json *params =
      CppMcp::findMember(message, CppMcp::kKeyParams);
  if (params == nullptr || !params->is_object()) {
    return {};
  }
  const std::string method = CppMcp::getStringOr(message, CppMcp::kKeyMethod);
  if (method == CppMcp::toString(CppMcp::MethodNames::ToolsCall) ||
      method == CppMcp::toString(CppMcp::MethodNames::PromptsGet)) {
    return CppMcp::getStringOr(*params, "name");
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::ResourcesRead)) {
    return CppMcp::getStringOr(*params, "uri");
  }
  if (method == CppMcp::toString(CppMcp::MethodNames::TasksGet) ||
      method == CppMcp::toString(CppMcp::MethodNames::TasksUpdate) ||
      method == CppMcp::toString(CppMcp::MethodNames::TasksCancel)) {
    return CppMcp::getStringOr(*params, "taskId");
  }
  return {};
}

jsoncons::json mcpMessageArguments(const jsoncons::json &message) {
  const jsoncons::json *params =
      CppMcp::findMember(message, CppMcp::kKeyParams);
  if (params == nullptr || !params->is_object()) {
    return jsoncons::json::object();
  }
  return CppMcp::getObjectMemberOr(*params, "arguments");
}

static bool isHeaderPrimitiveSchema(const jsoncons::json &schema) {
  if (!schema.is_object() || !schema.contains("type") ||
      !schema["type"].is_string()) {
    return false;
  }
  const std::string type = schema["type"].as<std::string>();
  return type == "string" || type == "integer" || type == "boolean";
}

static void collectSpecs(const jsoncons::json &schema,
                         std::vector<std::string> path,
                         std::vector<McpHeaderParamSpec> &out) {
  if (!schema.is_object()) {
    return;
  }

  if (schema.contains("x-mcp-header") && schema["x-mcp-header"].is_string() &&
      isHeaderPrimitiveSchema(schema)) {
    const std::string header_name = schema["x-mcp-header"].as<std::string>();
    if (isValidHttpFieldNameToken(header_name) && !path.empty()) {
      McpHeaderParamSpec spec;
      spec.header_name = header_name;
      spec.path = std::move(path);
      out.push_back(std::move(spec));
      return;
    }
  }

  if (!schema.contains("properties") || !schema["properties"].is_object()) {
    return;
  }
  for (const auto &member : schema["properties"].object_range()) {
    std::vector<std::string> child_path = path;
    child_path.push_back(std::string(member.key()));
    collectSpecs(member.value(), std::move(child_path), out);
  }
}

std::vector<McpHeaderParamSpec> collectMcpHeaderParamSpecs(
    const jsoncons::json &schema) {
  std::vector<McpHeaderParamSpec> specs;
  collectSpecs(schema, {}, specs);
  // SEP-2243 / tools.md: `x-mcp-header` values MUST be case-insensitively
  // unique within an inputSchema. A collision makes the whole tool definition
  // invalid; return no specs so the transport treats the tool as having no
  // header params rather than mirroring an ambiguous set. (collect_specs
  // already restricts traversal to `properties` chains, excluding
  // items/composition/$ref.)
  std::set<std::string> seen;
  for (const McpHeaderParamSpec &spec : specs) {
    std::string lowered = asciiLower(spec.header_name);
    if (!seen.insert(std::move(lowered)).second) {
      return {};
    }
  }
  return specs;
}

const jsoncons::json *findJsonAtPath(const jsoncons::json &root,
                                     const std::vector<std::string> &path) {
  const jsoncons::json *cur = &root;
  for (const std::string &key : path) {
    if (!cur->is_object() || !cur->contains(key)) {
      return nullptr;
    }
    cur = &cur->at(key);
  }
  return cur;
}

std::optional<std::string> jsonPrimitiveToMcpHeaderString(
    const jsoncons::json &value) {
  if (value.is_null()) {
    return std::nullopt;
  }
  if (value.is_string()) {
    return value.as<std::string>();
  }
  if (value.is_bool()) {
    return value.as<bool>() ? std::string("true") : std::string("false");
  }
  if (value.is_int64()) {
    return std::to_string(value.as<std::int64_t>());
  }
  if (value.is_uint64()) {
    return std::to_string(value.as<std::uint64_t>());
  }
  return std::nullopt;
}

bool mcpHeaderValueMatchesJsonPrimitive(const jsoncons::json &body_value,
                                        const std::string &decoded_header) {
  if (body_value.is_int64() || body_value.is_uint64()) {
    try {
      size_t pos = 0;
      const double parsed = std::stold(decoded_header, &pos);
      if (pos != decoded_header.size()) {
        return false;
      }
      const double body =
          body_value.is_int64()
              ? static_cast<double>(body_value.as<std::int64_t>())
              : static_cast<double>(body_value.as<std::uint64_t>());
      return parsed == body;
    } catch (...) {
      return false;
    }
  }
  const std::optional<std::string> expected =
      jsonPrimitiveToMcpHeaderString(body_value);
  return expected.has_value() && *expected == decoded_header;
}

}  // namespace CppMcp
