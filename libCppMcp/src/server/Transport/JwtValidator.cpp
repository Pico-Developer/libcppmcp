// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/JwtValidator.h"

#include "private/common/MCPJson.h"
#include "private/server/Transport/JwksCache.h"
#include "private/server/Transport/MCPOAuthInternal.h"

#include "common/MCPDefines.h"
#include "server/Transport/MCPOAuth.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <openssl/bio.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>

namespace CppMcpServer {

namespace {

constexpr std::size_t kMaxJwtBytes = 64 * 1024;
constexpr std::size_t kMaxJwtSegmentBytes = 32 * 1024;

TokenValidationResult fail(const std::string &error,
                           const std::string &description) {
  TokenValidationResult r;
  r.ok = false;
  r.error = error;
  r.error_description = description;
  return r;
}

// Split "a.b.c" into its three dot-delimited parts. Returns false unless there
// are exactly three non-empty segments.
bool splitJwt(const std::string &token, std::string &header_b64,
              std::string &payload_b64, std::string &sig_b64) {
  const size_t first = token.find('.');
  if (first == std::string::npos) {
    return false;
  }
  const size_t second = token.find('.', first + 1);
  if (second == std::string::npos) {
    return false;
  }
  if (token.find('.', second + 1) != std::string::npos) {
    return false;
  }
  header_b64 = token.substr(0, first);
  payload_b64 = token.substr(first + 1, second - first - 1);
  sig_b64 = token.substr(second + 1);
  return !header_b64.empty() && !payload_b64.empty() && !sig_b64.empty();
}

const EVP_MD *digestForAlg(const std::string &alg) {
  if (alg == "RS256" || alg == "ES256" || alg == "HS256") {
    return EVP_sha256();
  }
  if (alg == "RS384" || alg == "ES384" || alg == "HS384") {
    return EVP_sha384();
  }
  if (alg == "RS512" || alg == "ES512" || alg == "HS512") {
    return EVP_sha512();
  }
  return nullptr;
}

EVP_PKEY *loadPublicKeyFromPem(const std::string &pem) {
  BIO *bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
  if (!bio) {
    return nullptr;
  }
  EVP_PKEY *pkey = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
  BIO_free(bio);
  return pkey;
}

// Convert a raw JWS ECDSA signature (r||s, fixed-width) into DER for OpenSSL.
bool ecdsaRawToDer(const std::string &raw, std::string &der) {
  if (raw.size() % 2 != 0) {
    return false;
  }
  const int half = static_cast<int>(raw.size() / 2);
  BIGNUM *r = BN_bin2bn(reinterpret_cast<const unsigned char *>(raw.data()),
                        half, nullptr);
  BIGNUM *s =
      BN_bin2bn(reinterpret_cast<const unsigned char *>(raw.data() + half),
                half, nullptr);
  if (!r || !s) {
    BN_free(r);
    BN_free(s);
    return false;
  }
  ECDSA_SIG *sig = ECDSA_SIG_new();
  if (!sig) {
    BN_free(r);
    BN_free(s);
    return false;
  }
  // Takes ownership of r and s.
  ECDSA_SIG_set0(sig, r, s);
  unsigned char *out = nullptr;
  const int len = i2d_ECDSA_SIG(sig, &out);
  bool ok = false;
  if (len > 0 && out) {
    der.assign(reinterpret_cast<char *>(out), static_cast<size_t>(len));
    ok = true;
  }
  if (out) {
    OPENSSL_free(out);
  }
  ECDSA_SIG_free(sig);
  return ok;
}

size_t requiredHmacKeyBytes(const std::string &alg) {
  if (alg == "HS256") {
    return 32;
  }
  if (alg == "HS384") {
    return 48;
  }
  if (alg == "HS512") {
    return 64;
  }
  return 0;
}

size_t expectedEcdsaSignatureBytes(const std::string &alg) {
  if (alg == "ES256") {
    return 64;
  }
  if (alg == "ES384") {
    return 96;
  }
  if (alg == "ES512") {
    return 132;
  }
  return 0;
}

int expectedEcdsaKeyBits(const std::string &alg) {
  if (alg == "ES256") {
    return 256;
  }
  if (alg == "ES384") {
    return 384;
  }
  if (alg == "ES512") {
    return 521;
  }
  return 0;
}

bool verifyHmac(const std::string &alg, const std::string &secret,
                const std::string &signing_input,
                const std::string &signature) {
  const EVP_MD *md = digestForAlg(alg);
  const size_t minimum_key_bytes = requiredHmacKeyBytes(alg);
  if (!md || minimum_key_bytes == 0 || secret.size() < minimum_key_bytes) {
    return false;
  }
  unsigned char out[EVP_MAX_MD_SIZE];
  unsigned int out_len = 0;
  if (!HMAC(md, secret.data(), static_cast<int>(secret.size()),
            reinterpret_cast<const unsigned char *>(signing_input.data()),
            signing_input.size(), out, &out_len)) {
    return false;
  }
  if (out_len != signature.size()) {
    return false;
  }
  // Constant-time comparison.
  return CRYPTO_memcmp(out, signature.data(), out_len) == 0;
}

bool verifyAsymmetric(const std::string &alg, const std::string &pem,
                      const std::string &signing_input,
                      const std::string &signature) {
  const EVP_MD *md = digestForAlg(alg);
  if (!md) {
    return false;
  }
  EVP_PKEY *pkey = loadPublicKeyFromPem(pem);
  if (!pkey) {
    return false;
  }

  std::string der_sig;
  const unsigned char *sig_ptr = nullptr;
  size_t sig_len = 0;
  if (alg.rfind("ES", 0) == 0) {
    const size_t expected_signature_bytes = expectedEcdsaSignatureBytes(alg);
    if (expected_signature_bytes == 0 ||
        signature.size() != expected_signature_bytes ||
        EVP_PKEY_base_id(pkey) != EVP_PKEY_EC ||
        EVP_PKEY_bits(pkey) != expectedEcdsaKeyBits(alg) ||
        !ecdsaRawToDer(signature, der_sig)) {
      EVP_PKEY_free(pkey);
      return false;
    }
    sig_ptr = reinterpret_cast<const unsigned char *>(der_sig.data());
    sig_len = der_sig.size();
  } else {
    if (alg.rfind("RS", 0) != 0 || EVP_PKEY_base_id(pkey) != EVP_PKEY_RSA ||
        EVP_PKEY_bits(pkey) < 2048) {
      EVP_PKEY_free(pkey);
      return false;
    }
    sig_ptr = reinterpret_cast<const unsigned char *>(signature.data());
    sig_len = signature.size();
  }

  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  bool ok = false;
  if (ctx && EVP_DigestVerifyInit(ctx, nullptr, md, nullptr, pkey) == 1 &&
      EVP_DigestVerifyUpdate(
          ctx, reinterpret_cast<const unsigned char *>(signing_input.data()),
          signing_input.size()) == 1) {
    ok = EVP_DigestVerifyFinal(ctx, sig_ptr, sig_len) == 1;
  }
  if (ctx) {
    EVP_MD_CTX_free(ctx);
  }
  EVP_PKEY_free(pkey);
  return ok;
}

// True if `value` matches any entry of the `aud` claim (string or array).
bool audienceMatches(const jsoncons::json &claims, const std::string &value) {
  if (!claims.contains("aud")) {
    return false;
  }
  const jsoncons::json &aud = claims["aud"];
  if (aud.is_string()) {
    return aud.as<std::string>() == value;
  }
  if (aud.is_array()) {
    for (const auto &a : aud.array_range()) {
      if (a.is_string() && a.as<std::string>() == value) {
        return true;
      }
    }
  }
  return false;
}

int64_t nowEpochSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::optional<int64_t> numericDate(const jsoncons::json &claims,
                                   const char *name) {
  if (!claims.contains(name) || !claims[name].is_number()) {
    return std::nullopt;
  }
  if (claims[name].is_double()) {
    const double value = claims[name].as<double>();
    if (!std::isfinite(value) || std::floor(value) != value ||
        value < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
        value > static_cast<double>(std::numeric_limits<int64_t>::max())) {
      return std::nullopt;
    }
    return static_cast<int64_t>(value);
  }
  if (claims[name].is_uint64()) {
    const uint64_t value = claims[name].as<uint64_t>();
    if (value > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
      return std::nullopt;
    }
    return static_cast<int64_t>(value);
  }
  return claims[name].as<int64_t>();
}

}  // namespace

bool JwtValidator::issuerAllowed(const std::string &issuer) const {
  const auto &allowed =
      config_.issuers.empty() ? config_.authorization_servers : config_.issuers;
  for (const std::string &configured_issuer : allowed) {
    if (configured_issuer == issuer) {
      return true;
    }
  }
  return false;
}

TokenValidationResult JwtValidator::validate(const std::string &token) {
  if (token.empty() || token.size() > kMaxJwtBytes) {
    return fail("invalid_token", "JWT exceeds the supported size");
  }
  std::string header_b64, payload_b64, sig_b64;
  if (!splitJwt(token, header_b64, payload_b64, sig_b64)) {
    return fail("invalid_token", "Malformed JWT");
  }
  if (header_b64.size() > kMaxJwtSegmentBytes ||
      payload_b64.size() > kMaxJwtSegmentBytes ||
      sig_b64.size() > kMaxJwtSegmentBytes) {
    return fail("invalid_token", "JWT segment exceeds the supported size");
  }

  std::string header_jsonObj, payload_jsonObj, signature;
  if (!CppMcp::base64UrlDecode(header_b64, header_jsonObj) ||
      !CppMcp::base64UrlDecode(payload_b64, payload_jsonObj) ||
      !CppMcp::base64UrlDecode(sig_b64, signature)) {
    return fail("invalid_token", "JWT contains invalid base64url");
  }

  auto header = CppMcp::parseJson(header_jsonObj);
  auto payload = CppMcp::parseJson(payload_jsonObj);
  if (!header || !header->is_object() || !payload || !payload->is_object()) {
    return fail("invalid_token", "JWT header/payload not a JSON object");
  }
  if (header->contains("crit") || header->contains("b64")) {
    return fail("invalid_token", "Unsupported critical JWT header");
  }
  if (header->contains("kid") && !(*header)["kid"].is_string()) {
    return fail("invalid_token", "JWT kid must be a string");
  }

  const std::string alg = CppMcp::getStringOr(*header, "alg");
  if (alg.empty() || alg == "none") {
    return fail("invalid_token", "Unsupported or missing alg");
  }
  if (digestForAlg(alg) == nullptr) {
    return fail("invalid_token", "Unsupported alg: " + alg);
  }
  // Optional per-deployment algorithm allowlist (defense-in-depth against
  // algorithm-substitution): when configured, reject any alg not listed.
  if (!config_.allowed_algorithms.empty()) {
    bool allowed = false;
    for (const auto &a : config_.allowed_algorithms) {
      if (a == alg) {
        allowed = true;
        break;
      }
    }
    if (!allowed) {
      return fail("invalid_token", "Algorithm not permitted: " + alg);
    }
  }

  // Resolve the verification key by kid.
  const std::string kid = CppMcp::getStringOr(*header, "kid");
  ResolvedKey key;
  if (!jwks_.resolve(kid, key)) {
    return fail("invalid_token", "No verification key for kid");
  }

  // If the key source pinned an algorithm, it must match the token header.
  if (!key.algorithm.empty() && key.algorithm != alg) {
    return fail("invalid_token", "Token alg does not match key alg");
  }

  const std::string signing_input = header_b64 + "." + payload_b64;
  const bool is_hmac = alg.rfind("HS", 0) == 0;
  bool sig_ok = false;
  if (is_hmac) {
    if (!key.is_symmetric) {
      return fail("invalid_token", "HMAC alg requires a symmetric key");
    }
    sig_ok = verifyHmac(alg, key.key, signing_input, signature);
  } else {
    if (key.is_symmetric) {
      return fail("invalid_token", "Asymmetric alg requires a public key");
    }
    sig_ok = verifyAsymmetric(alg, key.key, signing_input, signature);
  }
  if (!sig_ok) {
    return fail("invalid_token", "Signature verification failed");
  }

  const jsoncons::json &claims = *payload;
  const int64_t now = nowEpochSeconds();
  const int64_t skew = std::max<int64_t>(0, config_.clock_skew_seconds);

  const std::optional<int64_t> expiration = numericDate(claims, "exp");
  if (!expiration.has_value()) {
    return fail("invalid_token", "Token missing numeric exp");
  }
  if (now - skew > *expiration) {
    return fail("invalid_token", "Token expired");
  }
  if (claims.contains("nbf")) {
    const std::optional<int64_t> not_before = numericDate(claims, "nbf");
    if (!not_before.has_value()) {
      return fail("invalid_token", "Token has non-numeric nbf");
    }
    if (now + skew < *not_before) {
      return fail("invalid_token", "Token not yet valid");
    }
  }

  const std::string iss = CppMcp::getStringOr(claims, "iss");
  if (iss.empty() || !issuerAllowed(iss)) {
    return fail("invalid_token", "Untrusted issuer");
  }

  // RFC 8707 audience binding: the token MUST be issued for this resource.
  // This check is mandatory and fail-closed: a validator with no configured
  // resource cannot bind audience and MUST reject rather than accept any
  // token. `enableOAuth` also refuses to start without a resource.
  if (config_.resource.empty()) {
    return fail("invalid_token",
                "Server resource identifier not configured; cannot validate "
                "token audience");
  }
  if (!audienceMatches(claims, config_.resource)) {
    return fail("invalid_token", "Token audience does not match resource");
  }

  TokenValidationResult result;
  result.ok = true;
  result.principal = CppMcp::getStringOr(claims, "sub");
  result.scopes = CppMcpServer::OAuth::scopesFromClaims(claims);
  result.claims = claims;
  return result;
}

JwtValidator::JwtValidator(CppMcpServer::OAuth::OAuthConfig config)
    : config_(config), jwks_(std::move(config)) {}

JwtValidator::~JwtValidator() = default;

}  // namespace CppMcpServer
