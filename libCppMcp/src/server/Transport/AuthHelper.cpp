// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/AuthHelper.h"

#include "private/common/MCPTypesJson.h"
#include "private/server/Transport/JwtValidator.h"
#include "private/server/Transport/MCPOAuthInternal.h"

#include "server/Transport/MCPOAuth.h"

#include <Poco/URI.h>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace CppMcpServer {

namespace McpOAuth = CppMcpServer::OAuth;

namespace {

std::string normalizedHttpsHost(const std::string &url) {
  try {
    Poco::URI uri(url);
    if (uri.getScheme() != "https" || uri.getHost().empty()) {
      return {};
    }
    std::string host = OAuth::toLowerAscii(uri.getHost());
    const unsigned short port = uri.getPort();
    if (port != 0 && port != 443) {
      host += ":" + std::to_string(port);
    }
    return host;
  } catch (...) {
    return {};
  }
}

bool isAbsoluteHttpsUrl(const std::string &url) {
  try {
    Poco::URI uri(url);
    return uri.getScheme() == "https" && !uri.getHost().empty() &&
           uri.getFragment().empty();
  } catch (...) {
    return false;
  }
}

bool isAbsoluteResourceUrl(const std::string &url) {
  try {
    Poco::URI uri(url);
    if (uri.getHost().empty() || !uri.getFragment().empty()) {
      return false;
    }
    if (uri.getScheme() == "https") {
      return true;
    }
    if (uri.getScheme() != "http") {
      return false;
    }
    const std::string host = OAuth::toLowerAscii(uri.getHost());
    return host == "localhost" || host == "127.0.0.1" || host == "::1" ||
           host == "0:0:0:0:0:0:0:1";
  } catch (...) {
    return false;
  }
}

bool isSupportedAlgorithm(const std::string &algorithm) {
  return algorithm == "RS256" || algorithm == "RS384" || algorithm == "RS512" ||
         algorithm == "ES256" || algorithm == "ES384" || algorithm == "ES512" ||
         algorithm == "HS256" || algorithm == "HS384" || algorithm == "HS512";
}

void validateOAuthConfig(const CppMcpServer::OAuth::OAuthConfig &config) {
  if (!isAbsoluteResourceUrl(config.resource)) {
    throw std::invalid_argument(
        "enableOAuth: resource must use HTTPS or loopback HTTP");
  }
  if (config.authorization_servers.empty()) {
    throw std::invalid_argument(
        "enableOAuth: at least one authorization server is required");
  }
  for (const std::string &server : config.authorization_servers) {
    if (!isAbsoluteHttpsUrl(server)) {
      throw std::invalid_argument(
          "enableOAuth: authorization servers must be absolute HTTPS URLs");
    }
  }
  for (const std::string &issuer : config.issuers) {
    if (!isAbsoluteHttpsUrl(issuer)) {
      throw std::invalid_argument(
          "enableOAuth: issuers must be absolute HTTPS URLs");
    }
  }
  for (const std::string &algorithm : config.allowed_algorithms) {
    if (!isSupportedAlgorithm(algorithm)) {
      throw std::invalid_argument(
          "enableOAuth: allowed_algorithms contains an unsupported value");
    }
  }

  std::set<std::string> static_kids;
  for (const auto &key : config.static_keys) {
    if (!static_kids.insert(key.kid).second) {
      throw std::invalid_argument(
          "enableOAuth: duplicate static key kid is ambiguous");
    }
    if (key.key.empty()) {
      throw std::invalid_argument(
          "enableOAuth: static verification keys must not be empty");
    }
    if (key.algorithm.empty() || !isSupportedAlgorithm(key.algorithm)) {
      throw std::invalid_argument(
          "enableOAuth: static verification keys require a supported "
          "algorithm");
    }
    if (key.algorithm == "HS256" && key.key.size() < 32) {
      throw std::invalid_argument(
          "enableOAuth: HS256 static keys must contain at least 32 bytes");
    }
    if (key.algorithm == "HS384" && key.key.size() < 48) {
      throw std::invalid_argument(
          "enableOAuth: HS384 static keys must contain at least 48 bytes");
    }
    if (key.algorithm == "HS512" && key.key.size() < 64) {
      throw std::invalid_argument(
          "enableOAuth: HS512 static keys must contain at least 64 bytes");
    }
  }

  if (config.jwks_uri.empty()) {
    return;
  }
  const std::string jwks_host = normalizedHttpsHost(config.jwks_uri);
  if (jwks_host.empty()) {
    throw std::invalid_argument(
        "enableOAuth: jwks_uri must be an absolute HTTPS URL");
  }

  std::set<std::string> trusted_hosts;
  for (const std::string &issuer : config.issuers) {
    const std::string host = normalizedHttpsHost(issuer);
    if (!host.empty()) {
      trusted_hosts.insert(host);
    }
  }
  for (const std::string &server : config.authorization_servers) {
    const std::string host = normalizedHttpsHost(server);
    if (!host.empty()) {
      trusted_hosts.insert(host);
    }
  }
  for (const std::string &host : config.trusted_jwks_hosts) {
    if (!host.empty()) {
      trusted_hosts.insert(OAuth::toLowerAscii(host));
    }
  }
  if (trusted_hosts.find(jwks_host) == trusted_hosts.end()) {
    throw std::invalid_argument(
        "enableOAuth: jwks_uri host is not trusted by issuer configuration");
  }
}

bool mergeClaims(std::string &target_jsonObj,
                 const std::string &additional_jsonObj) {
  const std::optional<jsoncons::json> parsed_additional =
      CppMcp::jsonObjToJson(additional_jsonObj);
  const std::optional<jsoncons::json> parsed_target =
      CppMcp::jsonObjToJson(target_jsonObj);
  if (!parsed_additional.has_value() || !parsed_target.has_value()) {
    return false;
  }
  jsoncons::json merged = *parsed_target;
  if (parsed_additional->empty()) {
    return true;
  }
  for (const auto &member : parsed_additional->object_range()) {
    const std::string &key = member.key();
    merged[key] = member.value();
  }
  target_jsonObj = CppMcp::jsonObjFromJson(merged);
  return true;
}

}  // namespace

AuthHelper::AuthHelper() = default;
AuthHelper::~AuthHelper() = default;

void AuthHelper::setCustomAuthenticationCallback(
    CppMcpServer::CustomAuthenticationCallback callback) {
  std::lock_guard<std::mutex> lock(mutex_);
  custom_authentication_callback_ = std::move(callback);
}

void AuthHelper::setCustomAuthorizationCallback(
    CppMcpServer::CustomAuthorizationCallback callback) {
  std::lock_guard<std::mutex> lock(mutex_);
  custom_authorization_callback_ = std::move(callback);
}

void AuthHelper::enableOAuth(const CppMcpServer::OAuth::OAuthConfig &config) {
  CppMcpServer::OAuth::OAuthConfig effective = config;
  if (effective.issuers.empty()) {
    effective.issuers = effective.authorization_servers;
  }

  // Fail closed: a Resource Server MUST validate that access tokens were issued
  // for it (RFC 8707 audience binding). That check keys off `resource`; without
  // it the server would accept any validly-signed token from a trusted issuer.
  // Refuse to enable OAuth without a resource identifier rather than silently
  // skipping audience validation.
  if (effective.resource.empty()) {
    throw std::invalid_argument(
        "enableOAuth: OAuthConfig.resource must be set (RFC 8707 audience "
        "binding); refusing to enable OAuth without it");
  }
  validateOAuthConfig(effective);

  auto validator = std::make_shared<JwtValidator>(effective);
  const std::string metadata_url =
      McpOAuth::metadataUrlForResource(effective.resource);

  std::lock_guard<std::mutex> lock(mutex_);
  auth_mode_ = AuthMode::OAuth;
  oauth_config_ = effective;
  jwt_validator_ = std::move(validator);
  resource_metadata_url_ = metadata_url;
}

CppMcpServer::AuthenticationResult AuthHelper::authenticate(
    const CppMcpServer::AuthContext &context) const {
  CppMcpServer::AuthenticationResult result =
      runInternalOAuthAuthentication(context);
  if (!result.authenticated) {
    return result;
  }

  CppMcpServer::CustomAuthenticationCallback custom_callback;
  bool oauth_enabled = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    custom_callback = custom_authentication_callback_;
    oauth_enabled = auth_mode_ == AuthMode::OAuth;
  }
  if (!custom_callback) {
    return result;
  }

  CppMcpServer::AuthenticationResult additional;
  try {
    additional = custom_callback(context);
  } catch (const std::exception &) {
    return CppMcpServer::AuthenticationResult::deny(
        "Authentication callback failed", 500);
  } catch (...) {
    return CppMcpServer::AuthenticationResult::deny(
        "Authentication callback failed", 500);
  }
  if (!additional.authenticated) {
    return additional;
  }

  if (result.principal.empty()) {
    result.principal = std::move(additional.principal);
  }
  if (!mergeClaims(result.claims_jsonObj, additional.claims_jsonObj)) {
    return CppMcpServer::AuthenticationResult::deny(
        "Authentication callback returned malformed claims", 500);
  }
  const bool has_verified_oauth_scope_snapshot =
      oauth_enabled && context.transport != "stdio";
  if (!has_verified_oauth_scope_snapshot) {
    result.granted_scopes = std::move(additional.granted_scopes);
  }

  return result;
}

CppMcpServer::AuthorizationResult AuthHelper::authorize(
    const CppMcpServer::AuthContext &context,
    const CppMcpServer::AuthenticationResult &authentication) const {
  CppMcpServer::AuthorizationResult result =
      runInternalOAuthAuthorization(context, authentication);
  if (!result.authorized) {
    return result;
  }

  CppMcpServer::CustomAuthorizationCallback custom_callback;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    custom_callback = custom_authorization_callback_;
  }
  if (!custom_callback) {
    return CppMcpServer::AuthorizationResult::allow();
  }
  try {
    return custom_callback(context, authentication);
  } catch (const std::exception &) {
    return CppMcpServer::AuthorizationResult::deny(
        "Authorization callback failed", 500);
  } catch (...) {
    return CppMcpServer::AuthorizationResult::deny(
        "Authorization callback failed", 500);
  }
}

jsoncons::json AuthHelper::protectedResourceMetadata() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (auth_mode_ != AuthMode::OAuth) {
    return jsoncons::json(nullptr);
  }
  return McpOAuth::buildProtectedResourceMetadata(oauth_config_);
}

std::string AuthHelper::resourceMetadataUrl() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return resource_metadata_url_;
}

CppMcpServer::AuthenticationResult AuthHelper::runInternalOAuthAuthentication(
    const CppMcpServer::AuthContext &context) const {
  if (context.transport == "stdio") {
    return CppMcpServer::AuthenticationResult::allow();
  }

  CppMcpServer::OAuth::OAuthConfig cfg;
  std::string prm_url;
  std::shared_ptr<JwtValidator> validator_ptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auth_mode_ != AuthMode::OAuth || !jwt_validator_) {
      return CppMcpServer::AuthenticationResult::allow();
    }
    cfg = oauth_config_;
    prm_url = resource_metadata_url_;
    validator_ptr = jwt_validator_;
  }

  const std::string token = McpOAuth::bearerTokenFromHeaders(context.headers);
  if (token.empty()) {
    return CppMcpServer::AuthenticationResult::deny(
        "Unauthorized", 401,
        McpOAuth::buildChallenge(prm_url, {}, cfg.required_scopes, {}));
  }

  const TokenValidationResult validation = validator_ptr->validate(token);
  if (!validation.ok) {
    return CppMcpServer::AuthenticationResult::deny(
        "Unauthorized", 401,
        McpOAuth::buildChallenge(
            prm_url,
            validation.error.empty() ? "invalid_token" : validation.error,
            cfg.required_scopes, validation.error_description));
  }

  if (validation.principal.empty()) {
    return CppMcpServer::AuthenticationResult::deny(
        "Unauthorized", 401,
        McpOAuth::buildChallenge(
            prm_url, "invalid_token", cfg.required_scopes,
            "Token subject is required for task isolation"));
  }

  return CppMcpServer::AuthenticationResult::allow(
      validation.principal, CppMcp::jsonObjFromJson(validation.claims),
      validation.scopes);
}

CppMcpServer::AuthorizationResult AuthHelper::runInternalOAuthAuthorization(
    const CppMcpServer::AuthContext &context,
    const CppMcpServer::AuthenticationResult &authentication) const {
  if (context.transport == "stdio") {
    return CppMcpServer::AuthorizationResult::allow();
  }

  CppMcpServer::OAuth::OAuthConfig cfg;
  std::string prm_url;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (auth_mode_ != AuthMode::OAuth) {
      return CppMcpServer::AuthorizationResult::allow();
    }
    cfg = oauth_config_;
    prm_url = resource_metadata_url_;
  }

  const std::vector<std::string> required = McpOAuth::requiredScopesForJsonRpc(
      cfg, context.json_rpc_method,
      CppMcp::jsonValToJson(context.payload_jsonval)
          .value_or(jsoncons::json(nullptr)));
  if (required.empty()) {
    return CppMcpServer::AuthorizationResult::allow();
  }

  if (McpOAuth::hasAllScopes(authentication.granted_scopes, required)) {
    return CppMcpServer::AuthorizationResult::allow();
  }

  return CppMcpServer::AuthorizationResult::denyWithChallenge(
      "Forbidden", 403,
      McpOAuth::buildChallenge(
          prm_url, "insufficient_scope", required,
          "The access token does not include the required scope"));
}

}  // namespace CppMcpServer
