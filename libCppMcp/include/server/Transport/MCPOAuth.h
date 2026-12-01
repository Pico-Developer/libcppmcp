// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Transport-level request context supplied to authentication and
 * authorization callbacks.
 *
 * Fields are populated with the metadata available at the enforcement point.
 * HTTP-specific fields are empty for stdio. MCP 2026-07-28 is stateless;
 * request identity comes from authentication metadata.
 */
struct AuthContext {
  /** Transport name such as "http" or "stdio". */
  std::string transport;
  /** Negotiated/requested MCP protocol version when known. */
  std::string protocol_version;

  /** HTTP method for Streamable HTTP; empty for stdio. */
  std::string http_method;
  /** Raw request URI for HTTP; empty for stdio. */
  std::string uri;
  /** Request path for HTTP; empty for stdio. */
  std::string path;
  /** Remote peer address for HTTP; empty for stdio. */
  std::string remote_address;
  /**
   * Snapshot of HTTP headers with lowercase names; empty for stdio.
   *
   * The built-in HTTP transport normalizes names so callbacks can use
   * deterministic map lookup such as `headers.find("authorization")`.
   */
  std::map<std::string, std::string> headers;

  /** Raw request body/message size when known. */
  size_t body_size = 0;
  /** Complete serialized JSON payload. */
  std::string payload_jsonval = "null";
  /** JSON-RPC method when the payload is a request/notification. */
  std::string json_rpc_method;
  /** JSON-RPC id when present. */
  std::optional<CppMcp::RequestId> json_rpc_id;
  /** True for method-bearing messages without an id. */
  bool is_notification = false;
  /** Transport-specific metadata, e.g. HTTP operation. */
  std::string metadata_jsonObj = "{}";
};

/**
 * @brief Result returned by authentication callbacks.
 *
 * Use `allow(...)` to attach an authenticated principal/claims. Use
 * `deny(...)` to reject the request before dispatch. HTTP transports use
 * `http_status` and `www_authenticate` for the denial response; stdio converts
 * denials for id-bearing messages into JSON-RPC errors.
 */
struct AuthenticationResult {
  /** Whether authentication admitted the request. */
  bool authenticated = true;
  /** Trusted principal stamped into the request on success. */
  std::string principal;
  /** Validated or callback-supplied claims available to authorization. */
  std::string claims_jsonObj = "{}";
  /**
   * Trusted scopes stamped into request dispatch.
   *
   * Built-in OAuth populates this from verified JWT claims. Custom callbacks
   * may populate it when OAuth is disabled, but cannot override the built-in
   * verified scope snapshot.
   */
  std::vector<std::string> granted_scopes;

  /** HTTP status used for a denial. */
  int http_status = 401;
  /** Human-readable denial message. */
  std::string message = "Authentication failed";
  /**
   * Optional RFC 6750 challenge for an HTTP denial.
   *
   * Transport output rejects control characters and omits an unsafe value.
   */
  std::string www_authenticate;

  /**
   * @brief Builds an allowed authentication result.
   * @param principal Trusted application principal.
   * @param claims_jsonObj Claims made available to authorization.
   * @param granted_scopes Trusted scopes for request dispatch.
   * @return Admitted authentication result.
   */
  static AuthenticationResult allow(
      std::string principal = {}, std::string claims_jsonObj = "{}",
      std::vector<std::string> granted_scopes = {});
  /**
   * @brief Builds a denied authentication result.
   * @param message Human-readable denial reason.
   * @param http_status HTTP status, normally 401.
   * @param www_authenticate Optional bearer challenge.
   * @return Denied authentication result.
   */
  static AuthenticationResult deny(
      std::string message = "Authentication failed", int http_status = 401,
      std::string www_authenticate = {});
};

/**
 * @brief Result returned by authorization callbacks.
 *
 * Authorization runs after authentication. Denying an id-bearing JSON-RPC
 * request yields a JSON-RPC error response; denying a notification/no-response
 * message suppresses dispatch and does not emit a JSON-RPC body.
 */
struct AuthorizationResult {
  /** Whether authorization admitted the authenticated request. */
  bool authorized = true;
  /** HTTP status used for a denial. */
  int http_status = 403;
  /** Human-readable denial reason. */
  std::string message = "Forbidden";
  /** Optional JSON-RPC error data for id-bearing denied requests. */
  std::optional<std::string> data_jsonval;
  /**
   * Optional `WWW-Authenticate` challenge emitted on HTTP denials.
   *
   * Transport output rejects control characters and omits an unsafe value.
   */
  std::string www_authenticate;

  /**
   * @brief Builds an allowed authorization result.
   * @return Admitted authorization result.
   */
  static AuthorizationResult allow();
  /**
   * @brief Builds a denied authorization result.
   * @param message Human-readable denial reason.
   * @param http_status HTTP status, normally 403.
   * @param data_jsonval Optional JSON-RPC error data.
   * @return Denied authorization result.
   */
  static AuthorizationResult deny(
      std::string message = "Forbidden", int http_status = 403,
      std::optional<std::string> data_jsonval = std::nullopt);
  /**
   * @brief Builds a denied result carrying an authentication challenge.
   * @param message Human-readable denial reason.
   * @param http_status HTTP denial status.
   * @param www_authenticate Challenge header value.
   * @return Denied authorization result with a challenge.
   */
  static AuthorizationResult denyWithChallenge(std::string message,
                                               int http_status,
                                               std::string www_authenticate);
};

/** @brief Callback for custom authentication decisions. */
using CustomAuthenticationCallback =
    std::function<AuthenticationResult(const AuthContext &context)>;

/** @brief Callback for custom authorization decisions. */
using CustomAuthorizationCallback = std::function<AuthorizationResult(
    const AuthContext &context, const AuthenticationResult &authentication)>;

namespace OAuth {

/**
 * @brief Cryptographic family of a statically supplied verification key.
 *
 * `Unspecified` (default) infers the family from the `algorithm` prefix
 * (`HS*` → symmetric). Setting an explicit value lets the validator reject a
 * mislabeled key (e.g. a PEM public key configured with an `HS256` algorithm,
 * which would otherwise be used as an HMAC secret).
 */
enum class OAuthKeyType : std::uint8_t {
  /** Infer key family from the configured JWT algorithm. */
  Unspecified,
  /** Raw shared secret used by HMAC (`HS*`) algorithms. */
  Symmetric,
  /** PEM public key used by RSA or ECDSA algorithms. */
  Asymmetric,
};

/**
 * @brief A statically supplied JWT verification key.
 *
 * `key` is a PEM public key for asymmetric RSA/ECDSA algorithms or a raw shared
 * secret for HMAC algorithms (HS*). Empty `kid` matches tokens that omit `kid`.
 * `key_type` optionally pins the cryptographic family; when left
 * `Unspecified` it is inferred from `algorithm`.
 */
struct OAuthStaticKey {
  /** Optional JWT `kid`; empty matches tokens without `kid`. */
  std::string kid;
  /** Raw HMAC secret or PEM public key. */
  std::string key;
  /** Exact JWT algorithm permitted for this key. */
  std::string algorithm;
  /** Explicit or inferred cryptographic key family. */
  OAuthKeyType key_type = OAuthKeyType::Unspecified;
};

/**
 * @brief Declarative scope rule for a JSON string parameter.
 *
 * `method` is the JSON-RPC method to which the rule applies. `parameter` is a
 * dotted path under `params` such as `name`, `uri`, `ref.name`, or
 * `arguments.projectId`. `value` is matched exactly unless `prefix_match` is
 * true or `value` ends with `*`, in which case it is treated as a prefix.
 */
struct OAuthParameterScopeRule {
  /** JSON-RPC method to which the rule applies. */
  std::string method;
  /** Dotted string-valued path below request `params`. */
  std::string parameter;
  /** Exact value or prefix pattern to match. */
  std::string value;
  /** Whether `value` is interpreted as a prefix. */
  bool prefix_match = false;
  /** OAuth scopes required when this rule matches. */
  std::vector<std::string> scopes;
};

/**
 * @brief Shared OAuth protected-resource / JWT validation configuration.
 */
struct OAuthConfig {
  /** Canonical protected-resource identifier/audience. */
  std::string resource;
  /** Authorization server issuer/base URLs published in resource metadata. */
  std::vector<std::string> authorization_servers;
  /** Accepted JWT issuer claim values. */
  std::vector<std::string> issuers;
  /** Scopes advertised by protected-resource metadata. */
  std::vector<std::string> scopes_supported;
  /** Scopes required for every admitted request. */
  std::vector<std::string> required_scopes;
  /** Additional scopes required by JSON-RPC method name. */
  std::map<std::string, std::vector<std::string>> method_scopes;

  /** Tool-name scopes applied to `tools/call` params.name. */
  std::map<std::string, std::vector<std::string>> tool_scopes;
  /** Resource URI scopes applied to resource methods with params.uri. Keys may
   * be exact URIs or prefix patterns ending in `*`. */
  std::map<std::string, std::vector<std::string>> resource_scopes;
  /** Prompt-name scopes applied to `prompts/get` params.name. */
  std::map<std::string, std::vector<std::string>> prompt_scopes;
  /** Generic parameter rules for other MCP methods or argument-sensitive
   * policies that still fit declarative string matching. */
  std::vector<OAuthParameterScopeRule> parameter_scopes;

  /** HTTPS JWKS endpoint used for dynamic verification keys. */
  std::string jwks_uri;
  /**
   * Additional HTTPS hosts permitted for `jwks_uri` when it is not hosted by
   * one of the configured issuers/authorization servers. Empty by default so
   * JWKS retrieval is issuer-host pinned.
   */
  std::vector<std::string> trusted_jwks_hosts;
  /** Locally configured verification keys. */
  std::vector<OAuthStaticKey> static_keys;
  /**
   * Optional allowlist of accepted JWT `alg` values (e.g. {"RS256","ES256"}).
   * When non-empty, a token whose `alg` is not listed is rejected before
   * signature verification. When empty, all algorithms the implementation
   * supports are accepted (`alg: none` is always rejected). Restricting this to
   * the algorithms a deployment actually uses is defense-in-depth against
   * algorithm-substitution attacks.
   */
  std::vector<std::string> allowed_algorithms;
  /** Accepted clock skew for JWT NumericDate claims. */
  int64_t clock_skew_seconds = 60;
  /** Fresh JWKS cache lifetime. */
  int64_t jwks_cache_ttl_seconds = 300;
  /** Maximum seconds an expired JWKS cache may be used after refresh failure.
   */
  int64_t jwks_stale_grace_seconds = 300;
};

}  // namespace OAuth
}  // namespace CppMcpServer
