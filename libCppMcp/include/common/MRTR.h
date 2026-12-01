// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MCPTypes.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace CppMcp {

/**
 * @brief Typed building blocks for MCP Multi Round-Trip Requests (MRTR).
 *
 * In the MRTR model, client-owned operations such as sampling, elicitation, and
 * roots are never sent as direct server-initiated JSON-RPC requests. Instead a
 * server handler returns an `InputRequiredResult`. The client fulfills each
 * typed `InputRequest`, and the original operation is retried with matching
 * input responses and the opaque `requestState`.
 */

/**
 * @brief Sampling request for the model to invoke one Tool.
 */
struct ToolUseContent {
  /** Unique Tool-use identifier. */
  std::string id;
  /** Programmatic Tool name. */
  std::string name;
  /** Complete serialized Tool argument object. */
  std::string input_jsonObj = "{}";
  /** Optional application metadata preserved across sampling rounds. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Result of a prior sampling Tool use.
 */
struct ToolResultContent {
  /** Tool-use identifier this result fulfills. */
  std::string toolUseId;
  /** Standard unstructured Tool result content. */
  std::vector<ContentBlock> content;
  /** Optional structured Tool result. */
  std::optional<std::string> structuredContent_jsonval;
  /** Whether a Tool result represents an error. */
  bool isError = false;
  /** Optional application metadata preserved across sampling rounds. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief One content block in a sampling message.
 */
struct SamplingContent {
  /** Active text, image, audio, Tool-use, or Tool-result value. */
  std::variant<TextContent, ImageContent, AudioContent, ToolUseContent,
               ToolResultContent>
      value;

  /**
   * @brief Builds a text content block.
   * @param text UTF-8 text content.
   * @return Text sampling-content value.
   */
  static SamplingContent makeText(std::string text);

  /**
   * @brief Returns text when this is a text block.
   * @return Owned text, or nullopt for non-text blocks.
   */
  std::optional<std::string> text() const;
};

/**
 * @brief A sampling conversation message.
 */
struct SamplingMessage {
  /** Message author. */
  CppMcp::MessageRole role = CppMcp::MessageRole::User;
  /** One or more content blocks carried by this sampling message. */
  std::vector<SamplingContent> contents;
  /** Optional message `_meta` object. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief One advisory model-name hint.
 *
 * Unknown provider-defined members are retained as serialized JSON values.
 */
struct ModelHint {
  /** Optional model-name substring or provider-mapped hint. */
  std::optional<std::string> name;
  /** Unknown provider-defined hint members. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief Advisory model preferences for a sampling request.
 */
struct ModelPreferences {
  /**
   * Model hints in the order the client should evaluate them.
   */
  std::vector<ModelHint> hints;
  /** Optional importance of minimizing monetary cost, in the MCP range. */
  std::optional<double> costPriority;
  /** Optional importance of minimizing latency, in the MCP range. */
  std::optional<double> speedPriority;
  /** Optional importance of model capability, in the MCP range. */
  std::optional<double> intelligencePriority;

  /**
   * @brief Returns true when no preference fields are set.
   * @return True when serialization would contain no preference fields.
   */
  bool empty() const;
};

/** @brief Sampling Tool selection policy. */
enum class SamplingToolChoice : std::uint8_t {
  /** The model decides whether to invoke Tools. */
  Auto,
  /** The model must invoke at least one Tool. */
  Required,
  /** The model must not invoke Tools. */
  None,
};

/**
 * @brief Typed parameters for a `sampling/createMessage` request.
 *
 * `messages` and `maxTokens` are required by the spec; everything else is
 * optional. Tool fields require the client to declare `sampling.tools`.
 */
struct CreateMessageParams {
  /** Conversation messages supplied to the sampler. */
  std::vector<SamplingMessage> messages;
  /** Optional advisory model selection preferences. */
  std::optional<ModelPreferences> modelPreferences;
  /** Optional system prompt. */
  std::optional<std::string> systemPrompt;
  /** Optional context policy: `none`, `thisServer`, or `allServers`. */
  std::optional<std::string> includeContext;
  /** Optional sampling temperature. */
  std::optional<double> temperature;
  /** Required signed 64-bit maximum token count. */
  std::int64_t maxTokens = 0;
  /** Optional stop strings. */
  std::vector<std::string> stopSequences;
  /** Optional model-provider metadata object. */
  std::optional<std::string> metadata_jsonObj;
  /** Optional MCP Tool definitions; requires `sampling.tools`. */
  std::vector<ToolDefinition> tools;
  /** Optional Tool-use policy; requires `sampling.tools`. */
  std::optional<SamplingToolChoice> toolChoice;

  /**
   * @brief Reports whether `tools` or `toolChoice` is present.
   * @return True when the request needs `sampling.tools`.
   */
  bool wantsTools() const;
};

/**
 * @brief Typed result of a `sampling/createMessage` request.
 */
struct CreateMessageResult {
  /** Role of the generated message. */
  CppMcp::MessageRole role = CppMcp::MessageRole::Assistant;
  /** Generated content blocks. */
  std::vector<SamplingContent> contents;
  /** Model identifier reported by the sampling implementation. */
  std::string model;
  /** Optional provider-defined stop reason. */
  std::optional<std::string> stopReason;
  /** Optional result `_meta` object. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Canonical deprecated `sampling/createMessage` MRTR request.
 *
 * Sampling remains in the 2026-07-28 `InputRequest` union but is deprecated by
 * SEP-2577 for eventual removal.
 */
struct CreateMessageRequest {
  /** Sampling request parameters. */
  CreateMessageParams params;
};

/**
 * @brief Canonical `elicitation/create` MRTR request.
 */
struct ElicitRequest {
  /** Form or URL presentation mode. */
  CppMcp::ElicitationMode mode = CppMcp::ElicitationMode::Form;
  /** User-facing explanation. */
  std::string message;
  /**
   * Restricted top-level form schema for Form mode.
   *
   * Serialize the schema with any JSON library. It must use the restricted
   * primitive form-schema subset defined by MCP.
   */
  std::string requestedSchema_jsonObj = "{}";
  /** Absolute interaction URL for URL mode. */
  std::string url;
};

/** @brief One primitive value submitted by an elicitation form. */
using ElicitationValue = std::variant<std::string, std::int64_t, std::uint64_t,
                                      bool, std::vector<std::string>>;

/**
 * @brief Canonical elicitation response.
 */
struct ElicitResult {
  /** User decision. */
  CppMcp::ElicitationAction action = CppMcp::ElicitationAction::Cancel;
  /**
   * Submitted primitive form values. Presence, including an empty map, marks
   * an accepted Form response as carrying content. URL responses and
   * non-accept actions omit this member.
   */
  std::optional<std::map<std::string, ElicitationValue>> content;
};

/**
 * @brief One deprecated client root entry.
 */
struct Root {
  /** Required file URI. */
  std::string uri;
  /** Optional display name. */
  std::optional<std::string> name;
  /** Optional root `_meta` object. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Canonical deprecated `roots/list` MRTR request.
 */
struct ListRootsRequest {
  /** Optional request `_meta` object. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Canonical deprecated `roots/list` response.
 */
struct ListRootsResult {
  /** Client-approved roots. */
  std::vector<Root> roots;
};

/**
 * @brief Structurally valid extension-defined MRTR input request.
 */
struct CustomInputRequest {
  /** Extension-defined request method. */
  std::string method;
  /** Optional complete serialized params object. */
  std::optional<std::string> params_jsonObj;
};

/**
 * @brief Canonical or extension-defined MRTR input request.
 */
struct InputRequest {
  /** Active sampling, elicitation, roots, or custom request. */
  std::variant<CreateMessageRequest, ElicitRequest, ListRootsRequest,
               CustomInputRequest>
      value;
};

/**
 * @brief Canonical or extension-defined MRTR input response.
 */
struct InputResponse {
  /** Active canonical typed response or custom serialized response object. */
  std::variant<CreateMessageResult, ElicitResult, ListRootsResult, std::string>
      value;
};

/**
 * @brief Result requesting one or more MRTR inputs.
 */
struct InputRequiredResult {
  /** Server-assigned key to canonical or custom input request. */
  std::map<std::string, InputRequest> inputRequests;
  /** Opaque continuation value that the client must echo unchanged. */
  std::optional<std::string> requestState;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief SEP-2663 Task lifecycle status.
 */
enum class TaskStatus : std::uint8_t {
  /** Task is currently executing. */
  Working,
  /** Task is waiting for MRTR input. */
  InputRequired,
  /** Task completed and carries `result`. */
  Completed,
  /** Task failed and carries `error`. */
  Failed,
  /** Task was cancelled. */
  Cancelled,
};

/**
 * @brief Typed SEP-2663 Task state used by creation, polling, and
 * `notifications/tasks`.
 */
struct Task {
  /** Server-issued Task id. */
  std::string taskId;
  /** Current Task status. */
  TaskStatus status = TaskStatus::Working;
  /** Optional human-readable status message. */
  std::optional<std::string> statusMessage;
  /** ISO 8601 creation timestamp. */
  std::string createdAt;
  /** ISO 8601 last-update timestamp. */
  std::string lastUpdatedAt;
  /** Task TTL in milliseconds; null/unlimited is represented by nullopt. */
  std::optional<std::uint64_t> ttlMs;
  /** Optional suggested polling interval in milliseconds. */
  std::optional<std::uint64_t> pollIntervalMs;
  /** Outstanding typed MRTR requests for `input_required`. */
  std::map<std::string, InputRequest> inputRequests;
  /** Completed method result. */
  std::optional<std::string> result_jsonObj;
  /** Failed JSON-RPC error. */
  std::optional<JsonRpcError> error;
  /** Optional notification/result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Builds a typed `sampling/createMessage` input request.
 * @param params Typed sampling parameters.
 * @return Canonical sampling input request.
 */
InputRequest makeSamplingInputRequest(const CreateMessageParams &params);

/**
 * @brief Adds a sampling input request to an MRTR input-required result.
 * @param required Result that receives the input request.
 * @param key Server-assigned input-request key.
 * @param params Typed sampling parameters.
 */
void addSamplingInputRequest(InputRequiredResult &required,
                             const std::string &key,
                             const CreateMessageParams &params);

/**
 * @brief Builds an `input_required` result requesting one sampling round-trip.
 *
 * The result contains one `sampling/createMessage` request under `key` plus
 * `requestState`. The private wire adapter rejects it if the current client did
 * not declare sampling support.
 * @param key Server-assigned input-request key.
 * @param params Typed sampling parameters.
 * @param requestState Opaque continuation state echoed on retry.
 * @return Typed `InputRequiredResult`.
 */
InputRequiredResult requestSampling(const std::string &key,
                                    const CreateMessageParams &params,
                                    const std::string &requestState);

/**
 * @brief Builds a typed `elicitation/create` input request.
 * @param request Typed form or URL elicitation request.
 * @return Canonical elicitation input request.
 */
InputRequest makeElicitationInputRequest(const ElicitRequest &request);

/**
 * @brief Builds an `input_required` result requesting one elicitation
 * round-trip.
 *
 * The result carries one `elicitation/create` input request. The private wire
 * adapter rejects it if the current client did not declare elicitation.
 * @param key Server-assigned input-request key.
 * @param request Typed form or URL elicitation request.
 * @param requestState Opaque continuation state echoed on retry.
 * @return Typed `InputRequiredResult`.
 */
InputRequiredResult requestElicitation(const std::string &key,
                                       const ElicitRequest &request,
                                       const std::string &requestState);

/**
 * @brief Builds a typed `roots/list` input request.
 * @return Canonical roots input request.
 */
InputRequest makeRootsInputRequest();

/**
 * @brief Builds an `input_required` result requesting the client's roots.
 *
 * The result carries one `roots/list` input request. The private wire adapter
 * rejects it if the current client did not declare roots.
 * @param key Server-assigned input-request key.
 * @param requestState Opaque continuation state echoed on retry.
 * @return Typed `InputRequiredResult`.
 */
InputRequiredResult requestRoots(const std::string &key,
                                 const std::string &requestState);

/**
 * @brief Parses a serialized sampling response without exposing a JSON library.
 * @param response_jsonObj Complete response object.
 * @return Typed sampling response, or nullopt when malformed.
 */
std::optional<CreateMessageResult> parseCreateMessageResult(
    const std::string &response_jsonObj);

/**
 * @brief Parses a serialized elicitation response.
 * @param request Original elicitation request used for request-aware Form/URL
 * validation.
 * @param response_jsonObj Complete response object.
 * @return Typed elicitation response, or nullopt when invalid.
 */
std::optional<ElicitResult> parseElicitResult(
    const ElicitRequest &request, const std::string &response_jsonObj);

/**
 * @brief Parses a serialized roots response without exposing a JSON library.
 * @param response_jsonObj Complete response object.
 * @return Typed roots response, or nullopt when malformed.
 */
std::optional<ListRootsResult> parseListRootsResult(
    const std::string &response_jsonObj);

}  // namespace CppMcp
