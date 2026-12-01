// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "server/Transport/MCPOAuth.h"

#include <jsoncons/json.hpp>
#include <memory>
#include <mutex>
#include <string>

namespace CppMcpServer {

class JwtValidator;

/**
 * @brief Central authentication/authorization engine for MCP servers.
 *
 * AuthHelper composes built-in OAuth protected-resource checks with optional
 * application callbacks. It is transport-agnostic at the API boundary and uses
 * common auth/OAuth data structures, while keeping JWT/JWKS implementation
 * details hidden in the server library.
 */
class AuthHelper {
 public:
  AuthHelper();
  ~AuthHelper();

  void setCustomAuthenticationCallback(
      CppMcpServer::CustomAuthenticationCallback callback);
  void setCustomAuthorizationCallback(
      CppMcpServer::CustomAuthorizationCallback callback);
  void enableOAuth(const CppMcpServer::OAuth::OAuthConfig &config);

  CppMcpServer::AuthenticationResult authenticate(
      const CppMcpServer::AuthContext &context) const;

  CppMcpServer::AuthorizationResult authorize(
      const CppMcpServer::AuthContext &context,
      const CppMcpServer::AuthenticationResult &authentication) const;

  jsoncons::json protectedResourceMetadata() const;
  std::string resourceMetadataUrl() const;

 private:
  enum class AuthMode : std::uint8_t {
    None,
    OAuth,
  };

  CppMcpServer::AuthenticationResult runInternalOAuthAuthentication(
      const CppMcpServer::AuthContext &context) const;
  CppMcpServer::AuthorizationResult runInternalOAuthAuthorization(
      const CppMcpServer::AuthContext &context,
      const CppMcpServer::AuthenticationResult &authentication) const;

  mutable std::mutex mutex_;
  AuthMode auth_mode_ = AuthMode::None;
  CppMcpServer::OAuth::OAuthConfig oauth_config_;
  std::shared_ptr<JwtValidator> jwt_validator_;
  std::string resource_metadata_url_;
  CppMcpServer::CustomAuthenticationCallback custom_authentication_callback_;
  CppMcpServer::CustomAuthorizationCallback custom_authorization_callback_;
};

}  // namespace CppMcpServer
