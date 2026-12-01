// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/JwksCache.h"

#include "private/common/MCPJson.h"
#include "private/server/Logger.h"

#include "common/MCPDefines.h"

#include <Poco/Crypto/ECKey.h>
#include <Poco/Crypto/RSAKey.h>
#include <Poco/Net/Context.h>
#include <Poco/Net/HTTPRequest.h>
#include <Poco/Net/HTTPResponse.h>
#include <Poco/Net/HTTPSClientSession.h>
#include <Poco/URI.h>
#include <cstdint>
#include <istream>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/pem.h>
#include <sstream>
#include <vector>

namespace CppMcpServer {

namespace {

// Decode a base64url big-endian integer field into an OpenSSL BIGNUM.
BIGNUM *bignumFromBase64Url(const std::string &b64url) {
  std::string raw;
  if (!CppMcp::base64UrlDecode(b64url, raw) || raw.empty()) {
    return nullptr;
  }
  return BN_bin2bn(reinterpret_cast<const unsigned char *>(raw.data()),
                   static_cast<int>(raw.size()), nullptr);
}

// Serialize an EVP_PKEY to a PEM public-key string.
std::string pkeyToPem(EVP_PKEY *pkey) {
  BIO *bio = BIO_new(BIO_s_mem());
  if (!bio) {
    return {};
  }
  std::string pem;
  if (PEM_write_bio_PUBKEY(bio, pkey)) {
    char *data = nullptr;
    const std::int64_t len = BIO_get_mem_data(bio, &data);
    if (data && len > 0) {
      pem.assign(data, static_cast<size_t>(len));
    }
  }
  BIO_free(bio);
  return pem;
}

// Build a PEM public key from an RSA JWK (`n`, `e`).
std::string rsaJwkToPem(const std::string &n_b64, const std::string &e_b64) {
  BIGNUM *n = bignumFromBase64Url(n_b64);
  BIGNUM *e = bignumFromBase64Url(e_b64);
  if (!n || !e) {
    BN_free(n);
    BN_free(e);
    return {};
  }

  std::string pem;
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr);
  OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
  OSSL_PARAM *params = nullptr;
  EVP_PKEY *pkey = nullptr;

  if (ctx && bld && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, n) &&
      OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, e)) {
    params = OSSL_PARAM_BLD_to_param(bld);
  }
  if (params && EVP_PKEY_fromdata_init(ctx) > 0 &&
      EVP_PKEY_fromdata(ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params) > 0) {
    pem = pkeyToPem(pkey);
  }

  if (pkey) {
    EVP_PKEY_free(pkey);
  }
  OSSL_PARAM_free(params);
  OSSL_PARAM_BLD_free(bld);
  EVP_PKEY_CTX_free(ctx);
  BN_free(n);
  BN_free(e);
  return pem;
}

// Map a JWK EC curve name to an OpenSSL group name + field length.
const char *ecCurveGroupName(const std::string &crv, size_t &field_bytes) {
  if (crv == "P-256") {
    return field_bytes = 32, "prime256v1";
  }
  if (crv == "P-384") {
    return field_bytes = 48, "secp384r1";
  }
  if (crv == "P-521") {
    return field_bytes = 66, "secp521r1";
  }
  field_bytes = 0;
  return nullptr;
}

// Build a PEM public key from an EC JWK (`crv`, `x`, `y`).
std::string ecJwkToPem(const std::string &crv, const std::string &x_b64,
                       const std::string &y_b64) {
  size_t field_bytes = 0;
  const char *group_name = ecCurveGroupName(crv, field_bytes);
  if (!group_name) {
    return {};
  }
  std::string x;
  std::string y;
  if (!CppMcp::base64UrlDecode(x_b64, x) ||
      !CppMcp::base64UrlDecode(y_b64, y) || x.size() != field_bytes ||
      y.size() != field_bytes) {
    return {};
  }

  std::vector<unsigned char> public_point;
  public_point.reserve(1 + x.size() + y.size());
  public_point.push_back(0x04);  // uncompressed point form
  public_point.insert(public_point.end(), x.begin(), x.end());
  public_point.insert(public_point.end(), y.begin(), y.end());

  std::string pem;
  EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr);
  OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
  OSSL_PARAM *params = nullptr;
  EVP_PKEY *pkey = nullptr;

  if (ctx && bld &&
      OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME,
                                      group_name, 0) &&
      OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY,
                                       public_point.data(),
                                       public_point.size())) {
    params = OSSL_PARAM_BLD_to_param(bld);
  }
  if (params && EVP_PKEY_fromdata_init(ctx) > 0 &&
      EVP_PKEY_fromdata(ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params) > 0) {
    pem = pkeyToPem(pkey);
  }

  if (pkey) {
    EVP_PKEY_free(pkey);
  }
  OSSL_PARAM_free(params);
  OSSL_PARAM_BLD_free(bld);
  EVP_PKEY_CTX_free(ctx);
  return pem;
}

// Convert a single JWK object to a ResolvedKey; returns false if unsupported.
bool jwkToResolvedKey(const jsoncons::json &jwk, ResolvedKey &out) {
  const std::string use = CppMcp::getStringOr(jwk, "use");
  if (!use.empty() && use != "sig") {
    return false;
  }
  if (jwk.contains("key_ops")) {
    if (!jwk["key_ops"].is_array()) {
      return false;
    }
    bool permits_verify = false;
    for (const auto &operation : jwk["key_ops"].array_range()) {
      if (operation.is_string() && operation.as<std::string>() == "verify") {
        permits_verify = true;
      }
    }
    if (!permits_verify) {
      return false;
    }
  }
  const std::string kty = CppMcp::getStringOr(jwk, "kty");
  const std::string alg = CppMcp::getStringOr(jwk, "alg");
  if (kty == "RSA") {
    const std::string pem = rsaJwkToPem(CppMcp::getStringOr(jwk, "n"),
                                        CppMcp::getStringOr(jwk, "e"));
    if (pem.empty()) {
      return false;
    }
    out.key = pem;
    out.algorithm = alg;
    out.is_symmetric = false;
    return true;
  }
  if (kty == "EC") {
    const std::string pem = ecJwkToPem(CppMcp::getStringOr(jwk, "crv"),
                                       CppMcp::getStringOr(jwk, "x"),
                                       CppMcp::getStringOr(jwk, "y"));
    if (pem.empty()) {
      return false;
    }
    out.key = pem;
    out.algorithm = alg;
    out.is_symmetric = false;
    return true;
  }
  return false;
}

}  // namespace

bool JwksCache::staticLookup(const std::string &kid, ResolvedKey &out) const {
  const CppMcpServer::OAuth::OAuthStaticKey *match = nullptr;
  for (const auto &k : config_.static_keys) {
    if (k.kid != kid) {
      continue;
    }
    if (match != nullptr) {
      return false;
    }
    match = &k;
  }
  if (match == nullptr) {
    return false;
  }
  const auto &k = *match;
  const bool alg_is_hmac = k.algorithm.rfind("HS", 0) == 0;
  // `key_type`, when set, is authoritative and guards against the
  // RS256/HS256 confusion attack: a PEM public key mislabeled with an HS*
  // algorithm would otherwise be fed to HMAC as a shared secret, letting
  // anyone holding the public key forge tokens. Reject such mismatches.
  switch (k.key_type) {
    case CppMcpServer::OAuth::OAuthKeyType::Symmetric:
      if (!k.algorithm.empty() && !alg_is_hmac) {
        return false;  // symmetric key pinned to an asymmetric alg
      }
      out.is_symmetric = true;
      break;
    case CppMcpServer::OAuth::OAuthKeyType::Asymmetric:
      if (alg_is_hmac) {
        return false;  // asymmetric key must never be used as an HMAC
      }
      // secret
      out.is_symmetric = false;
      break;
    case CppMcpServer::OAuth::OAuthKeyType::Unspecified:
    default:
      // No explicit key_type: infer the family from the algorithm prefix.
      out.is_symmetric = alg_is_hmac;
      break;
  }
  out.key = k.key;
  out.algorithm = k.algorithm;
  return true;
}

bool JwksCache::cacheLookupLocked(const std::string &kid,
                                  ResolvedKey &out) const {
  auto it = jwks_keys_.find(kid);
  if (it == jwks_keys_.end()) {
    return false;
  }
  out = it->second;
  return true;
}

bool JwksCache::cacheFresh() const {
  if (!have_fetched_) {
    return false;
  }
  const auto age = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::steady_clock::now() - fetched_at_)
                       .count();
  return age < config_.jwks_cache_ttl_seconds;
}

bool JwksCache::resolve(const std::string &kid, ResolvedKey &out) {
  // Static keys take precedence and never require network access.
  if (staticLookup(kid, out)) {
    return true;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (cacheFresh() && cacheLookupLocked(kid, out)) {
      return true;
    }
  }

  // Cold/expired cache or an unknown kid: fetch WITHOUT holding the lock so a
  // slow JWKS endpoint cannot serialize/stall every concurrent validation.
  // Refreshing on an unknown kid is required for signing-key rotation even
  // while the prior cache entry is still fresh.
  std::map<std::string, ResolvedKey> fetched;
  const bool ok = fetchAndParse(fetched);

  std::lock_guard<std::mutex> lock(mutex_);
  if (ok) {
    jwks_keys_ = std::move(fetched);
    fetched_at_ = std::chrono::steady_clock::now();
    have_fetched_ = true;
    return cacheLookupLocked(kid, out);
  }
  // Transient fetch failure: serve stale keys only for a bounded grace
  // interval. After that, fail closed so removed/revoked keys cannot remain
  // valid indefinitely during a persistent JWKS outage.
  const auto age = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::steady_clock::now() - fetched_at_)
                       .count();
  const int64_t stale_limit =
      std::max<int64_t>(0, config_.jwks_cache_ttl_seconds) +
      std::max<int64_t>(0, config_.jwks_stale_grace_seconds);
  if (have_fetched_ && age <= stale_limit) {
    return cacheLookupLocked(kid, out);
  }
  return false;
}

// Fetch + parse the JWKS document into `out`. Does not touch shared cache state
// and does not require the lock to be held.
bool JwksCache::fetchAndParse(std::map<std::string, ResolvedKey> &out) const {
  if (config_.jwks_uri.empty()) {
    return false;
  }
  std::string body;
  if (!fetchJwks(config_.jwks_uri, body)) {
    return false;
  }
  auto parsed = CppMcp::parseJson(body);
  if (!parsed || !parsed->is_object() || !parsed->contains("keys") ||
      !(*parsed)["keys"].is_array()) {
    return false;
  }
  std::map<std::string, ResolvedKey> next;
  for (const auto &jwk : (*parsed)["keys"].array_range()) {
    const std::string kid = CppMcp::getStringOr(jwk, "kid");
    if (kid.empty() || next.find(kid) != next.end()) {
      return false;
    }
    ResolvedKey rk;
    if (!jwkToResolvedKey(jwk, rk)) {
      continue;
    }
    next[kid] = rk;
  }
  if (next.empty()) {
    return false;
  }
  out = std::move(next);
  return true;
}

bool JwksCache::fetchJwks(const std::string &uri_str, std::string &body) {
  try {
    Poco::URI uri(uri_str);
    if (uri.getScheme() != "https") {
      Logger::logEvent("JWKS URI must use HTTPS");
      return false;
    }
    Poco::Net::Context::Ptr context =
        new Poco::Net::Context(Poco::Net::Context::CLIENT_USE, "", "", "",
                               Poco::Net::Context::VERIFY_STRICT, 9, true,
                               "ALL:!ADH:!LOW:!EXP:!MD5:@STRENGTH");
    Poco::Net::HTTPSClientSession session(
        uri.getHost(), uri.getPort() == 0 ? 443 : uri.getPort(), context);
    // Bound connect/send/receive so a slow or hostile JWKS endpoint cannot
    // stall the auth path indefinitely.
    session.setTimeout(Poco::Timespan(5, 0));  // 5s
    std::string path = uri.getPathAndQuery();
    if (path.empty()) {
      path = "/";
    }
    Poco::Net::HTTPRequest request(Poco::Net::HTTPRequest::HTTP_GET, path,
                                   Poco::Net::HTTPMessage::HTTP_1_1);
    request.set("Accept", "application/json");
    session.sendRequest(request);
    Poco::Net::HTTPResponse response;
    std::istream &rs = session.receiveResponse(response);
    if (response.getStatus() != Poco::Net::HTTPResponse::HTTP_OK) {
      Logger::logEvent("JWKS fetch returned HTTP " +
                       std::to_string(response.getStatus()));
      return false;
    }
    // Cap the body to guard against memory-exhaustion from a huge response.
    static constexpr size_t kMaxJwksBytes = 1u << 20;  // 1 MiB
    std::ostringstream oss;
    char buf[8192];
    size_t total = 0;
    while (rs.good()) {
      rs.read(buf, sizeof(buf));
      const std::streamsize n = rs.gcount();
      if (n <= 0) {
        break;
      }
      total += static_cast<size_t>(n);
      if (total > kMaxJwksBytes) {
        Logger::logEvent("JWKS response exceeds size cap");
        return false;
      }
      oss.write(buf, n);
    }
    body = oss.str();
    return true;
  } catch (const std::exception &) {
    Logger::logEvent("JWKS fetch failed");
    return false;
  }
}

JwksCache::JwksCache(CppMcpServer::OAuth::OAuthConfig config)
    : config_(std::move(config)) {}

JwksCache::~JwksCache() = default;

}  // namespace CppMcpServer
