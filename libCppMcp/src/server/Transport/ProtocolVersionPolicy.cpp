// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/ProtocolVersionPolicy.h"

#include <cctype>

namespace CppMcpServer {

namespace {

// Trims ASCII whitespace from `token`.
std::string trimAsciiWhitespace(const std::string &token) {
  size_t begin = 0;
  while (begin < token.size() &&
         std::isspace(static_cast<unsigned char>(token[begin]))) {
    ++begin;
  }
  size_t end = token.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(token[end - 1]))) {
    --end;
  }
  return token.substr(begin, end - begin);
}

// Consumes one comma-separated field (`cur`), comparing it against the
// canonical value seen so far. Returns false when a non-empty field disagrees
// with the canonical value (i.e. the concatenated header is inconsistent).
// Clears `cur` for the next field; sets `canonical` on the first non-empty
// field.
bool consumeVersionField(std::string &cur, std::string &canonical) {
  const std::string token = trimAsciiWhitespace(cur);
  cur.clear();
  if (token.empty()) {
    return true;
  }
  if (canonical.empty()) {
    canonical = token;
    return true;
  }
  return token == canonical;
}

}  // namespace

std::string ProtocolVersionPolicy::normalize(const std::string &headerValue) {
  // The MCP-Protocol-Version header carries a single negotiated version
  // (basic/transports.md, Protocol Version Header). Some HTTP stacks
  // concatenate repeated headers into a comma-separated list; accept such a
  // list only if all values are identical after trimming, otherwise return
  // empty so the caller can reject it with 400.
  std::string canonical;
  std::string cur;
  for (char ch : headerValue) {
    if (ch == ',') {
      if (!consumeVersionField(cur, canonical)) {
        return std::string();
      }
    } else {
      cur.push_back(ch);
    }
  }
  if (!consumeVersionField(cur, canonical)) {
    return std::string();
  }
  return canonical;
}

}  // namespace CppMcpServer
