// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Transport/StdioTransport.h"

#include "private/common/MCPJson.h"
#include "private/common/MCPTransportDefines.h"
#include "private/common/MCPTypesJson.h"
#include "private/common/Platform/StdinReader.h"
#include "private/server/Logger.h"
#include "private/server/Transport/McpWireProtocol.h"

#include "common/MCPDefines.h"

#include <chrono>
#include <cstddef>
#include <iostream>
#include <optional>
#include <string>

namespace CppMcpServer {

static CppMcpServer::AuthContext makeStdioAuthContext(
    const jsoncons::json &payload, size_t body_size) {
  CppMcpServer::AuthContext context;
  context.transport = "stdio";
  context.body_size = body_size;
  context.payload_jsonval = CppMcp::jsonValFromJson(payload);
  if (payload.is_object()) {
    context.json_rpc_method =
        payload.get_value_or<std::string>(CppMcp::kKeyMethod, std::string(""));
    const jsoncons::json *id = CppMcp::findMember(payload, CppMcp::kKeyId);
    if (id != nullptr) {
      context.json_rpc_id = CppMcp::requestIdFromJson(*id);
    }
    context.is_notification = payload.contains(CppMcp::kKeyMethod) &&
                              !payload.contains(CppMcp::kKeyId);
  }
  return context;
}

// StdioTransport
// ============================================================================

StdioTransport::StdioTransport() : stdin_reader_(CppMcp::createStdinReader()) {}

StdioTransport::~StdioTransport() {
  stopping_.store(true);
  shutdownAndWait();
}

// StdioTransport::sendMessage
// ---------------------------------------------------------------------------
bool StdioTransport::sendMessage(std::string_view stream_key,
                                 std::string_view message_jsonObj) {
  // stdio has a single output stream; the stream key only matters for HTTP
  // multiplexing. All inline responses, progress, and subscription
  // notifications share stdout.
  (void)stream_key;

  // Serialize stdout writes; each MCP message is a single newline-delimited
  // line and the server MUST NOT write anything to stdout that is not a valid
  // MCP message (basic/transports.md). The explicit flush is required so the
  // peer receives the message immediately over a pipe ('\n' alone does not
  // flush, unlike std::endl).
  std::lock_guard<std::mutex> lock(cout_mutex_);
  std::cout << message_jsonObj << '\n' << std::flush;
  return std::cout.good();
}

// StdioTransport::start
// ---------------------------------------------------------------------------
void StdioTransport::start() {
  if (stopping_.load()) {
    return;
  }

  Logger::logEvent(
      "Stdio transport started; reading JSON-RPC messages from stdin");

  stdin_buffer_.clear();
  bool eof_reached = false;
  while (!stopping_.load()) {
    // Extract and dispatch every complete line already in the buffer before
    // reading more. This keeps a single source of truth for buffering (our
    // own string) and avoids the poll()/std::cin split-brain where iostream
    // had drained the kernel fd but poll() still reported "nothing to read".
    std::string::size_type newline_pos;
    while ((newline_pos = stdin_buffer_.find('\n')) != std::string::npos) {
      std::string line = stdin_buffer_.substr(0, newline_pos);
      stdin_buffer_.erase(0, newline_pos + 1);
      if (discarding_oversized_line_) {
        discarding_oversized_line_ = false;
        continue;
      }
      processStdinLine(line);
    }

    if (eof_reached) {
      // Honor a final message that arrived without a trailing newline.
      std::string line;
      line.swap(stdin_buffer_);
      if (!discarding_oversized_line_) {
        processStdinLine(line);
      }
      break;
    }

    // Cap the unterminated buffer so a never-newline stream cannot grow without
    // bound. Emit one error frame for the offending message and then discard
    // bytes until its terminating newline. The discard state (not a fresh
    // threshold re-cross) drives suppression, so a single giant line yields a
    // single error frame rather than one per read chunk.
    if (stdin_buffer_.size() > CppMcp::kStreamableHttpMaxBodyBytes) {
      if (!discarding_oversized_line_) {
        const jsoncons::json resp = McpWireProtocol::makeInvalidRequestResponse(
            nullptr, "Invalid Request: stdio message exceeds maximum size");
        sendMessage("", CppMcp::dumpCompact(resp));
        discarding_oversized_line_ = true;
      }
      stdin_buffer_.clear();
    }

    std::string read_chunk;
    const CppMcp::StdinReadStatus read_status = stdin_reader_->read(
        read_chunk, std::chrono::milliseconds(CppMcp::kStdioReadTimeoutMs));
    if (read_status == CppMcp::StdinReadStatus::Timeout) {
      continue;
    }
    if (read_status == CppMcp::StdinReadStatus::Error) {
      break;
    }
    if (read_status == CppMcp::StdinReadStatus::EndOfFile) {
      // EOF: drain any final line(s) still buffered, then stop.
      eof_reached = true;
      continue;
    }
    stdin_buffer_.append(read_chunk);
  }

  // Join any in-flight request workers before returning so the owner can safely
  // destroy handlers; without this, a worker could still be running
  // message_handler_ when MCPServer tears down its handler state. Idempotent
  // with the destructor.
  shutdownAndWait();
}

void StdioTransport::requestStop() { stopping_.store(true); }

void StdioTransport::processStdinLine(const std::string &line) {
  if (line.empty()) {
    return;
  }
  if (line.size() > CppMcp::kStreamableHttpMaxBodyBytes) {
    const jsoncons::json resp = McpWireProtocol::makeInvalidRequestResponse(
        nullptr, "Invalid Request: stdio message exceeds maximum size");
    sendMessage("", CppMcp::dumpCompact(resp));
    return;
  }

  std::optional<jsoncons::json> parsed = CppMcp::parseJson(line);

  if (!parsed) {
    Logger::logEvent("Failed to parse JSON-RPC request");
    // JSON-RPC parse error response (id must be null).
    sendMessage("",
                CppMcp::dumpCompact(McpWireProtocol::makeParseErrorResponse()));
    return;
  }

  const jsoncons::json &parsed_request = *parsed;

  if (!messageHandler()) {
    return;
  }

  // Stateless model: JSON-RPC batch arrays are rejected.
  if (parsed_request.is_array()) {
    sendMessage(
        "",
        CppMcp::dumpCompact(McpWireProtocol::makeInvalidRequestResponse(
            nullptr, "Invalid Request: JSON-RPC batches are not supported")));
    return;
  }

  // Shared admission pipeline: authenticate -> stamp principal/scopes ->
  // preflight -> authorize -> rate-limit. stdio has no bearer auth by default,
  // so the stamp erases any client-supplied principal (anti-spoofing).
  const std::size_t line_size = line.size();
  const AdmitOutcome outcome =
      admitRequest("stdio", line, [line_size](std::string_view body) {
        const std::optional<jsoncons::json> parsed_body =
            CppMcp::parseJson(std::string(body));
        return makeStdioAuthContext(
            parsed_body.value_or(jsoncons::json(nullptr)), line_size);
      });

  if (outcome.action == AdmitAction::Reject) {
    // stdio has one shared channel and only speaks JSON-RPC bodies; emit the
    // denial (when one is due) on the request's stream key.
    if (outcome.denial_jsonObj.has_value()) {
      sendMessage(outcome.stream_key, *outcome.denial_jsonObj);
    }
    return;
  }

  // Notifications (DispatchNoResponse) are quick, fire-and-forget state updates
  // that must take effect in stream order. Process them synchronously so a
  // later request cannot race ahead. Only requests are dispatched
  // asynchronously, so a long-running tools/call never blocks the read loop.
  if (outcome.action == AdmitAction::DispatchNoResponse) {
    if (outcome.request_jsonObj.has_value()) {
      (void)messageHandler()(*outcome.request_jsonObj);
    }
    return;
  }

  if (!outcome.request_jsonObj.has_value()) {
    return;
  }
  if (!executeRequestAsync(*outcome.request_jsonObj)) {
    const std::optional<jsoncons::json> admitted =
        CppMcp::parseJson(*outcome.request_jsonObj);
    if (admitted.has_value()) {
      sendMessage(
          outcome.stream_key,
          CppMcp::dumpCompact(McpWireProtocol::makeInternalErrorResponse(
              (*admitted)[CppMcp::kKeyId], "Server is shutting down")));
    }
  }
}

}  // namespace CppMcpServer
