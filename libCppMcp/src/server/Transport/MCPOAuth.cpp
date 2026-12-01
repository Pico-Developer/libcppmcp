// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Transport/MCPOAuth.h"

#include "private/common/MCPTypesJson.h"
#include "private/server/Transport/MCPOAuthInternal.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace CppMcpServer {

namespace OAuth {

const char *const kProtectedResourcePath =
    "/.well-known/oauth-protected-resource";

}  // namespace OAuth

AuthenticationResult AuthenticationResult::allow(
    std::string principal, std::string claims_jsonObj,
    std::vector<std::string> granted_scopes) {
  AuthenticationResult result;
  result.authenticated = true;
  result.principal = std::move(principal);
  result.claims_jsonObj = std::move(claims_jsonObj);
  result.granted_scopes = std::move(granted_scopes);
  return result;
}

AuthenticationResult AuthenticationResult::deny(std::string message,
                                                int http_status,
                                                std::string www_authenticate) {
  AuthenticationResult result;
  result.authenticated = false;
  result.http_status = http_status;
  result.message = std::move(message);
  result.www_authenticate = std::move(www_authenticate);
  return result;
}

AuthorizationResult AuthorizationResult::allow() {
  AuthorizationResult result;
  result.authorized = true;
  return result;
}

AuthorizationResult AuthorizationResult::deny(
    std::string message, int http_status,
    std::optional<std::string> data_jsonval) {
  AuthorizationResult result;
  result.authorized = false;
  result.http_status = http_status;
  result.message = std::move(message);
  result.data_jsonval = std::move(data_jsonval);
  return result;
}

AuthorizationResult AuthorizationResult::denyWithChallenge(
    std::string message, int http_status, std::string www_authenticate) {
  AuthorizationResult result;
  result.authorized = false;
  result.http_status = http_status;
  result.message = std::move(message);
  result.www_authenticate = std::move(www_authenticate);
  return result;
}

namespace OAuth {

namespace {

jsoncons::json toJsonArray(const std::vector<std::string> &values) {
  jsoncons::json arr(jsoncons::json_array_arg);
  for (const auto &v : values) {
    arr.push_back(v);
  }
  return arr;
}

std::string joinScopes(const std::vector<std::string> &scopes) {
  std::string out;
  for (size_t i = 0; i < scopes.size(); ++i) {
    if (i != 0) {
      out += " ";
    }
    out += scopes[i];
  }
  return out;
}

void appendScopes(std::vector<std::string> &out,
                  const std::vector<std::string> &scopes) {
  out.insert(out.end(), scopes.begin(), scopes.end());
}

void appendExactMapScopes(
    std::vector<std::string> &out,
    const std::map<std::string, std::vector<std::string>> &scope_map,
    const std::string &value) {
  auto it = scope_map.find(value);
  if (it != scope_map.end()) {
    appendScopes(out, it->second);
  }
}

void appendPatternMapScopes(
    std::vector<std::string> &out,
    const std::map<std::string, std::vector<std::string>> &scope_map,
    const std::string &value) {
  for (const auto &kv : scope_map) {
    if (matchConfiguredValue(value, kv.first)) {
      appendScopes(out, kv.second);
    }
  }
}

const jsoncons::json *memberOrNull(const jsoncons::json &obj,
                                   const std::string &key) {
  if (!obj.is_object() || !obj.contains(key)) {
    return nullptr;
  }
  return &obj.at(key);
}

// Appends one `key="value"` parameter to a `WWW-Authenticate: Bearer` header
// being built in `oss`. Applies RFC 7235/7230 quoted-string escaping (`\` and
// `"`); a value containing a control character (incl. CR/LF) cannot be safely
// represented and would enable header injection, so that parameter is dropped
// entirely. `first` tracks whether a leading space or a `, ` separator is used.
void appendChallengeParam(std::ostringstream &oss, bool &first,
                          const std::string &key, const std::string &value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (const char c : value) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc == 0x7f) {
      return;  // control character: drop this parameter
    }
    if (c == '\\' || c == '"') {
      escaped.push_back('\\');
    }
    escaped.push_back(c);
  }
  oss << (first ? " " : ", ") << key << "=\"" << escaped << "\"";
  first = false;
}

}  // namespace

std::string toLowerAscii(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

bool startsWithCaseInsensitive(const std::string &value,
                               const std::string &prefix) {
  if (value.size() < prefix.size()) {
    return false;
  }
  return toLowerAscii(value.substr(0, prefix.size())) == toLowerAscii(prefix);
}

std::string trimAscii(const std::string &value) {
  size_t first = 0;
  while (first < value.size() &&
         std::isspace(static_cast<unsigned char>(value[first]))) {
    ++first;
  }
  size_t last = value.size();
  while (last > first &&
         std::isspace(static_cast<unsigned char>(value[last - 1]))) {
    --last;
  }
  return value.substr(first, last - first);
}

std::string headerValueCaseInsensitive(
    const std::map<std::string, std::string> &headers,
    const std::string &name) {
  const std::string wanted = toLowerAscii(name);
  for (const auto &kv : headers) {
    if (toLowerAscii(kv.first) == wanted) {
      return kv.second;
    }
  }
  return {};
}

std::string bearerTokenFromHeaders(
    const std::map<std::string, std::string> &headers) {
  const std::string authorization =
      trimAscii(headerValueCaseInsensitive(headers, "Authorization"));
  constexpr const char *kBearer = "Bearer";
  if (!startsWithCaseInsensitive(authorization, kBearer)) {
    return {};
  }
  if (authorization.size() == std::char_traits<char>::length(kBearer)) {
    return {};
  }
  if (!std::isspace(static_cast<unsigned char>(authorization[6]))) {
    return {};
  }
  return trimAscii(authorization.substr(7));
}

std::string joinUrlPath(const std::string &base, const std::string &path) {
  if (base.empty()) {
    return path;
  }
  if (path.empty()) {
    return base;
  }
  if (base.back() == '/' && path.front() == '/') {
    return base + path.substr(1);
  }
  if (base.back() != '/' && path.front() != '/') {
    return base + "/" + path;
  }
  return base + path;
}

std::string metadataUrlForResource(const std::string &resource) {
  const std::string well_known = kProtectedResourcePath;
  const size_t scheme = resource.find("://");
  if (scheme == std::string::npos) {
    return joinUrlPath(resource, well_known);
  }
  const size_t authority_start = scheme + 3;
  const size_t path_start = resource.find_first_of("/?#", authority_start);
  if (path_start == std::string::npos || resource[path_start] != '/') {
    return resource.substr(0, path_start) + well_known;
  }
  const std::string origin = resource.substr(0, path_start);
  const size_t path_end = resource.find_first_of("?#", path_start);
  const std::string path = resource.substr(
      path_start, path_end == std::string::npos ? std::string::npos
                                                : path_end - path_start);
  if (path == "/" || path.empty()) {
    return origin + well_known;
  }
  return origin + joinUrlPath(well_known, path);
}

std::vector<std::string> uniqueScopes(const std::vector<std::string> &scopes) {
  std::vector<std::string> out;
  for (const auto &scope : scopes) {
    if (scope.empty()) {
      continue;
    }
    if (std::find(out.begin(), out.end(), scope) == out.end()) {
      out.push_back(scope);
    }
  }
  return out;
}

std::vector<std::string> scopesFromClaims(const jsoncons::json &claims) {
  std::vector<std::string> scopes;
  if (!claims.is_object()) {
    return scopes;
  }
  if (claims.contains("scope") && claims["scope"].is_string()) {
    std::istringstream iss(claims["scope"].as<std::string>());
    std::string scope;
    while (iss >> scope) {
      scopes.push_back(scope);
    }
  }
  if (claims.contains("scp") && claims["scp"].is_array()) {
    for (const auto &scope : claims["scp"].array_range()) {
      if (scope.is_string()) {
        scopes.push_back(scope.as<std::string>());
      }
    }
  }
  return uniqueScopes(scopes);
}

bool hasAllScopes(const std::vector<std::string> &granted,
                  const std::vector<std::string> &required) {
  for (const auto &scope : required) {
    if (std::find(granted.begin(), granted.end(), scope) == granted.end()) {
      return false;
    }
  }
  return true;
}

jsoncons::json scopesToJsonArray(const std::vector<std::string> &scopes) {
  jsoncons::json arr(jsoncons::json_array_arg);
  for (const auto &scope : scopes) {
    arr.push_back(scope);
  }
  return arr;
}

bool matchConfiguredValue(const std::string &actual,
                          const std::string &configured, bool prefix_match) {
  if (prefix_match) {
    return actual.rfind(configured, 0) == 0;
  }
  if (!configured.empty() && configured.back() == '*') {
    const std::string prefix = configured.substr(0, configured.size() - 1);
    return actual.rfind(prefix, 0) == 0;
  }
  return actual == configured;
}

std::string stringAtDottedPath(const jsoncons::json &root, std::string path) {
  if (path.rfind("params.", 0) == 0) {
    path = path.substr(7);
  }
  const jsoncons::json *current = &root;
  size_t pos = 0;
  while (pos <= path.size()) {
    const size_t dot = path.find('.', pos);
    const std::string segment = path.substr(
        pos, dot == std::string::npos ? std::string::npos : dot - pos);
    if (segment.empty()) {
      return {};
    }
    current = memberOrNull(*current, segment);
    if (!current) {
      return {};
    }
    if (dot == std::string::npos) {
      break;
    }
    pos = dot + 1;
  }
  return current->is_string() ? current->as<std::string>() : std::string();
}

std::string stringParamFromPayload(const jsoncons::json &payload,
                                   const std::string &name) {
  const jsoncons::json *params = memberOrNull(payload, "params");
  return params ? stringAtDottedPath(*params, name) : std::string();
}

std::vector<std::string> requiredScopesForJsonRpc(
    const OAuthConfig &config, const std::string &json_rpc_method,
    const jsoncons::json &payload) {
  std::vector<std::string> required = config.required_scopes;
  if (!json_rpc_method.empty()) {
    auto it = config.method_scopes.find(json_rpc_method);
    if (it != config.method_scopes.end()) {
      appendScopes(required, it->second);
    }
  }

  if (json_rpc_method == "tools/call") {
    const std::string name = stringParamFromPayload(payload, "name");
    if (!name.empty()) {
      appendExactMapScopes(required, config.tool_scopes, name);
    }
  } else if (json_rpc_method == "resources/read") {
    const std::string uri = stringParamFromPayload(payload, "uri");
    if (!uri.empty()) {
      appendPatternMapScopes(required, config.resource_scopes, uri);
    }
  } else if (json_rpc_method == "prompts/get") {
    const std::string name = stringParamFromPayload(payload, "name");
    if (!name.empty()) {
      appendExactMapScopes(required, config.prompt_scopes, name);
    }
  }

  const jsoncons::json *params = memberOrNull(payload, "params");
  if (params) {
    for (const auto &rule : config.parameter_scopes) {
      if (!rule.method.empty() && rule.method != json_rpc_method) {
        continue;
      }
      const std::string value = stringAtDottedPath(*params, rule.parameter);
      if (!value.empty() &&
          matchConfiguredValue(value, rule.value, rule.prefix_match)) {
        appendScopes(required, rule.scopes);
      }
    }
  }

  return uniqueScopes(required);
}

jsoncons::json buildProtectedResourceMetadata(const OAuthConfig &config) {
  jsoncons::json doc(jsoncons::json_object_arg);
  doc["resource"] = config.resource;
  doc["authorization_servers"] = toJsonArray(config.authorization_servers);
  if (!config.scopes_supported.empty()) {
    doc["scopes_supported"] = toJsonArray(config.scopes_supported);
  }
  jsoncons::json methods(jsoncons::json_array_arg);
  methods.push_back("header");
  doc["bearer_methods_supported"] = methods;
  return doc;
}

std::string buildChallenge(const std::string &resource_metadata_url,
                           const std::string &error,
                           const std::vector<std::string> &scopes,
                           const std::string &error_description) {
  std::ostringstream oss;
  oss << "Bearer";
  bool first = true;
  if (!error.empty()) {
    appendChallengeParam(oss, first, "error", error);
  }
  if (!error_description.empty()) {
    appendChallengeParam(oss, first, "error_description", error_description);
  }
  if (!scopes.empty()) {
    appendChallengeParam(oss, first, "scope", joinScopes(scopes));
  }
  if (!resource_metadata_url.empty()) {
    appendChallengeParam(oss, first, "resource_metadata",
                         resource_metadata_url);
  }
  return oss.str();
}

}  // namespace OAuth
}  // namespace CppMcpServer
