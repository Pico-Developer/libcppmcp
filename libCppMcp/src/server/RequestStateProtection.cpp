// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/RequestStateProtection.h"

#include "private/common/MCPJson.h"
#include "private/common/Platform/SecureRandom.h"

#include "common/MCPDefines.h"

#include <chrono>
#include <cstring>
#include <limits>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <utility>

namespace CppMcpServer {

namespace {

constexpr const char *kProtectedRequestStatePrefixV2 = "mcpstate.v2.";
constexpr const char *kProtectedRequestStatePrefixV3 = "mcpstate.v3.";
constexpr int64_t kRequestStateClockSkewSeconds = 60;
constexpr size_t kAes256GcmKeyLen = 32;
constexpr size_t kAes256GcmNonceLen = 12;
constexpr size_t kAes256GcmTagLen = 16;
constexpr const char *kAes256GcmKeyLabel = "mcpstate-aes256gcm-v1";
constexpr size_t kMaxRequestStateBytes = 64 * 1024;
constexpr size_t kMaxProtectedRequestStateBytes = 128 * 1024;
// Minimum secret length for the AEAD path. The key is HMAC-derived from the
// secret, so a short/low-entropy secret weakens the whole scheme; require at
// least 256 bits of key material as documented in MRTR.h.
constexpr size_t kMinAeadSecretLen = 32;

bool hasReplayResistantBinding(const RequestStateBinding &binding) {
  return !binding.protocol_version.empty() && !binding.method.empty() &&
         binding.ttl_seconds > 0 && !binding.request_digest.empty();
}

int64_t nowEpochSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string hmacSha256(const std::string &secret, const std::string &data) {
  unsigned char out[EVP_MAX_MD_SIZE];
  unsigned int out_len = 0;
  if (!HMAC(EVP_sha256(), secret.data(), static_cast<int>(secret.size()),
            reinterpret_cast<const unsigned char *>(data.data()), data.size(),
            out, &out_len)) {
    return std::string();
  }
  return std::string(reinterpret_cast<char *>(out), out_len);
}

bool constantTimeEquals(const std::string &a, const std::string &b) {
  if (a.size() != b.size()) {
    return false;
  }
  unsigned char diff = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
  }
  return diff == 0;
}

// Builds the bound envelope JSON (shared between v2 HMAC and v3 AEAD formats).
std::string buildBoundEnvelope(const std::string &requestState,
                               const RequestStateBinding &binding) {
  jsoncons::json envelope(jsoncons::json_object_arg);
  envelope["_p"] = CppMcp::base64Encode(requestState);
  if (!binding.protocol_version.empty()) {
    envelope["pv"] = binding.protocol_version;
  }
  if (!binding.method.empty()) {
    envelope["m"] = binding.method;
  }
  if (!binding.principal.empty()) {
    envelope["pr"] = binding.principal;
  }
  if (binding.ttl_seconds > 0) {
    // Guard against overflow when a pathological TTL is supplied.
    const int64_t now = nowEpochSeconds();
    if (binding.ttl_seconds > std::numeric_limits<int64_t>::max() - now) {
      envelope["exp"] = std::numeric_limits<int64_t>::max();
    } else {
      envelope["exp"] = now + binding.ttl_seconds;
    }
  }
  if (!binding.request_digest.empty()) {
    envelope["d"] = binding.request_digest;
  }
  return envelope.to_string();
}

// Builds Associated Data (AAD) for AEAD encryption, binding state to request
// context per SEP-2322 to prevent cross-protocol/cross-method/cross-principal
// replay. Fields are length-prefixed (not delimiter-joined) so distinct
// bindings can never produce a colliding AAD string (e.g. principal "a|m=b"
// cannot be confused with method "b").
std::string buildAad(const std::string &prefix,
                     const RequestStateBinding &binding) {
  auto appendField = [](std::string &aad, const std::string &tag,
                        const std::string &value) {
    // tag | 8-byte big-endian length | raw bytes
    aad += tag;
    uint64_t n = static_cast<uint64_t>(value.size());
    for (int shift = 56; shift >= 0; shift -= 8) {
      aad += static_cast<char>((n >> shift) & 0xFF);
    }
    aad += value;
  };
  std::string aad;
  appendField(aad, "v", prefix);
  appendField(aad, "pv", binding.protocol_version);
  appendField(aad, "m", binding.method);
  appendField(aad, "pr", binding.principal);
  return aad;
}

// Verifies binding fields in a parsed envelope; returns decoded inner payload
// on success, nullopt on any binding/format mismatch.
std::optional<std::string> verifyBoundEnvelope(
    const jsoncons::json &envelope, const RequestStateBinding &expected) {
  if (!envelope.is_object() || !envelope.contains("_p") ||
      !envelope["_p"].is_string()) {
    return std::nullopt;
  }
  // Check protocol version if expected
  if (!expected.protocol_version.empty()) {
    if (!envelope.contains("pv") || !envelope["pv"].is_string()) {
      return std::nullopt;
    }
    const std::string actual_pv = envelope["pv"].as<std::string>();
    if (!constantTimeEquals(actual_pv, expected.protocol_version)) {
      return std::nullopt;
    }
  }
  // Check method if expected
  if (!expected.method.empty()) {
    if (!envelope.contains("m") || !envelope["m"].is_string()) {
      return std::nullopt;
    }
    const std::string actual_m = envelope["m"].as<std::string>();
    if (!constantTimeEquals(actual_m, expected.method)) {
      return std::nullopt;
    }
  }
  // Check expiry
  if (expected.ttl_seconds > 0) {
    if (!envelope.contains("exp") || !envelope["exp"].is_number()) {
      return std::nullopt;
    }
    const int64_t exp = envelope["exp"].as<int64_t>();
    // Compare as (now - skew) > exp to avoid overflow when exp is near
    // INT64_MAX.
    if (nowEpochSeconds() - kRequestStateClockSkewSeconds > exp) {
      return std::nullopt;
    }
  }
  // Check principal exactly. An empty expected principal means the token must
  // be anonymous; it is not a wildcard that may accept principal-bound state.
  std::string actual_principal;
  if (envelope.contains("pr")) {
    if (!envelope["pr"].is_string()) {
      return std::nullopt;
    }
    actual_principal = envelope["pr"].as<std::string>();
  }
  if (!constantTimeEquals(actual_principal, expected.principal)) {
    return std::nullopt;
  }
  // Check request digest
  if (!expected.request_digest.empty()) {
    if (!envelope.contains("d") || !envelope["d"].is_string()) {
      return std::nullopt;
    }
    const std::string actual_d = envelope["d"].as<std::string>();
    if (!constantTimeEquals(actual_d, expected.request_digest)) {
      return std::nullopt;
    }
  }
  // Decode original payload
  std::string payload;
  if (!CppMcp::base64Decode(envelope["_p"].as<std::string>(), payload)) {
    return std::nullopt;
  }
  return payload;
}

// Derives an AES-256-GCM key from the server secret using HMAC-SHA256 with
// domain separation label.
std::string deriveAes256GcmKey(const std::string &secret) {
  std::string mac = hmacSha256(secret, kAes256GcmKeyLabel);
  // HMAC-SHA256 output is exactly 32 bytes, perfect for AES-256 key.
  if (mac.size() != kAes256GcmKeyLen) {
    return std::string();
  }
  return mac;
}

// AES-256-GCM encrypt plaintext with given key, nonce, and AAD. Returns
// (ciphertext, tag) pair on success, empty strings on failure.
std::pair<std::string, std::string> aes256GcmEncrypt(
    const std::string &key, const std::string &nonce, const std::string &aad,
    const std::string &plaintext) {
  std::pair<std::string, std::string> result;
  EVP_CIPHER_CTX *ctx = nullptr;
  int out_len = 0;
  int ciphertext_len = 0;
  if (key.size() != kAes256GcmKeyLen || nonce.size() != kAes256GcmNonceLen) {
    return result;
  }
  ctx = EVP_CIPHER_CTX_new();
  if (!ctx) {
    return result;
  }
  if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) !=
      1) {
    goto fail;
  }
  if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN,
                          static_cast<int>(nonce.size()), nullptr) != 1) {
    goto fail;
  }
  if (EVP_EncryptInit_ex(
          ctx, nullptr, nullptr,
          reinterpret_cast<const unsigned char *>(key.data()),
          reinterpret_cast<const unsigned char *>(nonce.data())) != 1) {
    goto fail;
  }
  // Add AAD
  if (!aad.empty()) {
    if (EVP_EncryptUpdate(ctx, nullptr, &out_len,
                          reinterpret_cast<const unsigned char *>(aad.data()),
                          static_cast<int>(aad.size())) != 1) {
      goto fail;
    }
  }
  // Encrypt plaintext
  result.first.resize(plaintext.size() + EVP_MAX_BLOCK_LENGTH);
  if (EVP_EncryptUpdate(
          ctx, reinterpret_cast<unsigned char *>(result.first.data()), &out_len,
          reinterpret_cast<const unsigned char *>(plaintext.data()),
          static_cast<int>(plaintext.size())) != 1) {
    goto fail;
  }
  ciphertext_len = out_len;
  if (EVP_EncryptFinal_ex(
          ctx, reinterpret_cast<unsigned char *>(result.first.data()) + out_len,
          &out_len) != 1) {
    goto fail;
  }
  ciphertext_len += out_len;
  result.first.resize(ciphertext_len);
  // Get tag
  result.second.resize(kAes256GcmTagLen);
  if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG,
                          static_cast<int>(kAes256GcmTagLen),
                          result.second.data()) != 1) {
    goto fail;
  }
  EVP_CIPHER_CTX_free(ctx);
  return result;
fail:
  if (ctx) {
    EVP_CIPHER_CTX_free(ctx);
  }
  result.first.clear();
  result.second.clear();
  return result;
}

// AES-256-GCM decrypt ciphertext with given key, nonce, AAD, and tag. Returns
// plaintext on success, nullopt on failure (tamper/invalid tag).
std::optional<std::string> aes256GcmDecrypt(const std::string &key,
                                            const std::string &nonce,
                                            const std::string &aad,
                                            const std::string &ciphertext,
                                            const std::string &tag) {
  std::optional<std::string> result;
  EVP_CIPHER_CTX *ctx = nullptr;
  std::string plaintext;
  int out_len = 0;
  int plaintext_len = 0;
  if (key.size() != kAes256GcmKeyLen || nonce.size() != kAes256GcmNonceLen ||
      tag.size() != kAes256GcmTagLen) {
    return std::nullopt;
  }
  ctx = EVP_CIPHER_CTX_new();
  if (!ctx) {
    return std::nullopt;
  }
  if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) !=
      1) {
    goto fail;
  }
  if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN,
                          static_cast<int>(nonce.size()), nullptr) != 1) {
    goto fail;
  }
  if (EVP_DecryptInit_ex(
          ctx, nullptr, nullptr,
          reinterpret_cast<const unsigned char *>(key.data()),
          reinterpret_cast<const unsigned char *>(nonce.data())) != 1) {
    goto fail;
  }
  // Set expected tag BEFORE finalization
  if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG,
                          static_cast<int>(tag.size()),
                          const_cast<char *>(tag.data())) != 1) {
    goto fail;
  }
  // Add AAD
  if (!aad.empty()) {
    if (EVP_DecryptUpdate(ctx, nullptr, &out_len,
                          reinterpret_cast<const unsigned char *>(aad.data()),
                          static_cast<int>(aad.size())) != 1) {
      goto fail;
    }
  }
  // Decrypt ciphertext
  plaintext.resize(ciphertext.size() + EVP_MAX_BLOCK_LENGTH);
  if (EVP_DecryptUpdate(
          ctx, reinterpret_cast<unsigned char *>(plaintext.data()), &out_len,
          reinterpret_cast<const unsigned char *>(ciphertext.data()),
          static_cast<int>(ciphertext.size())) != 1) {
    goto fail;
  }
  plaintext_len = out_len;
  // Finalize verifies tag; returns <=0 on tag mismatch/tamper.
  if (EVP_DecryptFinal_ex(
          ctx, reinterpret_cast<unsigned char *>(plaintext.data()) + out_len,
          &out_len) != 1) {
    goto fail;
  }
  plaintext_len += out_len;
  plaintext.resize(plaintext_len);
  EVP_CIPHER_CTX_free(ctx);
  result = std::move(plaintext);
  return result;
fail:
  if (ctx) {
    EVP_CIPHER_CTX_free(ctx);
  }
  return std::nullopt;
}

}  // namespace

std::string protectRequestStateHmacSha256(const std::string &requestState,
                                          const std::string &secret,
                                          const RequestStateBinding &binding) {
  if (secret.size() < kMinAeadSecretLen ||
      requestState.size() > kMaxRequestStateBytes ||
      !hasReplayResistantBinding(binding)) {
    return std::string();
  }
  const std::string envelope_json = buildBoundEnvelope(requestState, binding);
  const std::string envelope_b64 = CppMcp::base64Encode(envelope_json);
  const std::string signing_input =
      std::string(kProtectedRequestStatePrefixV2) + envelope_b64;
  const std::string mac = hmacSha256(secret, signing_input);
  if (mac.empty()) {
    return std::string();
  }
  return signing_input + "." + CppMcp::base64Encode(mac);
}

std::optional<std::string> verifyProtectedRequestStateHmacSha256(
    const std::string &protectedRequestState, const std::string &secret,
    const RequestStateBinding &expected_binding) {
  if (secret.size() < kMinAeadSecretLen ||
      protectedRequestState.size() > kMaxProtectedRequestStateBytes ||
      !hasReplayResistantBinding(expected_binding)) {
    return std::nullopt;
  }
  const std::string prefix(kProtectedRequestStatePrefixV2);
  if (protectedRequestState.compare(0, prefix.size(), prefix) != 0) {
    return std::nullopt;
  }
  const size_t dot = protectedRequestState.find('.', prefix.size());
  if (dot == std::string::npos ||
      protectedRequestState.find('.', dot + 1) != std::string::npos) {
    return std::nullopt;
  }
  const std::string signing_input = protectedRequestState.substr(0, dot);
  const std::string mac_b64 = protectedRequestState.substr(dot + 1);
  std::string supplied_mac;
  if (!CppMcp::base64Decode(mac_b64, supplied_mac)) {
    return std::nullopt;
  }
  const std::string expected_mac = hmacSha256(secret, signing_input);
  if (expected_mac.empty() || !constantTimeEquals(supplied_mac, expected_mac)) {
    return std::nullopt;
  }
  // Decode envelope
  std::string envelope_b64 =
      protectedRequestState.substr(prefix.size(), dot - prefix.size());
  std::string envelope_json;
  if (!CppMcp::base64Decode(envelope_b64, envelope_json)) {
    return std::nullopt;
  }
  auto envelope = CppMcp::parseJson(envelope_json);
  if (!envelope) {
    return std::nullopt;
  }
  return verifyBoundEnvelope(*envelope, expected_binding);
}

std::string protectRequestStateAes256Gcm(const std::string &requestState,
                                         const std::string &secret,
                                         const RequestStateBinding &binding) {
  if (secret.size() < kMinAeadSecretLen ||
      requestState.size() > kMaxRequestStateBytes ||
      !hasReplayResistantBinding(binding)) {
    return std::string();
  }
  const std::string key = deriveAes256GcmKey(secret);
  if (key.size() != kAes256GcmKeyLen) {
    return std::string();
  }
  // Generate random nonce
  std::string nonce(kAes256GcmNonceLen, '\0');
  if (!CppMcp::fillSecureRandom(reinterpret_cast<unsigned char *>(nonce.data()),
                                nonce.size())) {
    return std::string();
  }
  // Build and encrypt envelope with SEP-2322 compliant AAD
  const std::string envelope_json = buildBoundEnvelope(requestState, binding);
  const std::string prefix(kProtectedRequestStatePrefixV3);
  const std::string aad = buildAad(prefix, binding);
  auto [ciphertext, tag] = aes256GcmEncrypt(key, nonce, aad, envelope_json);
  if (ciphertext.empty() || tag.size() != kAes256GcmTagLen) {
    return std::string();
  }
  // Format: mcpstate.v3.<nonce_b64>.<ciphertext_b64>.<tag_b64>
  return prefix + CppMcp::base64Encode(nonce) + "." +
         CppMcp::base64Encode(ciphertext) + "." + CppMcp::base64Encode(tag);
}

std::optional<std::string> verifyProtectedRequestStateAes256Gcm(
    const std::string &protectedRequestState, const std::string &secret,
    const RequestStateBinding &expected_binding) {
  if (secret.size() < kMinAeadSecretLen ||
      protectedRequestState.size() > kMaxProtectedRequestStateBytes ||
      !hasReplayResistantBinding(expected_binding)) {
    return std::nullopt;
  }
  const std::string prefix(kProtectedRequestStatePrefixV3);
  if (protectedRequestState.compare(0, prefix.size(), prefix) != 0) {
    return std::nullopt;
  }
  // Parse parts: nonce.ciphertext.tag
  const size_t dot1 = protectedRequestState.find('.', prefix.size());
  if (dot1 == std::string::npos) {
    return std::nullopt;
  }
  const size_t dot2 = protectedRequestState.find('.', dot1 + 1);
  if (dot2 == std::string::npos ||
      protectedRequestState.find('.', dot2 + 1) != std::string::npos) {
    return std::nullopt;
  }
  const std::string nonce_b64 =
      protectedRequestState.substr(prefix.size(), dot1 - prefix.size());
  const std::string ciphertext_b64 =
      protectedRequestState.substr(dot1 + 1, dot2 - dot1 - 1);
  const std::string tag_b64 = protectedRequestState.substr(dot2 + 1);
  std::string nonce, ciphertext, tag;
  if (!CppMcp::base64Decode(nonce_b64, nonce) ||
      nonce.size() != kAes256GcmNonceLen ||
      !CppMcp::base64Decode(ciphertext_b64, ciphertext) ||
      !CppMcp::base64Decode(tag_b64, tag) || tag.size() != kAes256GcmTagLen) {
    return std::nullopt;
  }
  const std::string key = deriveAes256GcmKey(secret);
  if (key.size() != kAes256GcmKeyLen) {
    return std::nullopt;
  }
  // Decrypt and verify tag with SEP-2322 compliant AAD
  const std::string aad = buildAad(prefix, expected_binding);
  const auto envelope_json = aes256GcmDecrypt(key, nonce, aad, ciphertext, tag);
  if (!envelope_json) {
    return std::nullopt;
  }
  auto envelope = CppMcp::parseJson(*envelope_json);
  if (!envelope) {
    return std::nullopt;
  }
  return verifyBoundEnvelope(*envelope, expected_binding);
}

}  // namespace CppMcpServer
