// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

/**
 * @namespace CppMcp
 * @brief Shared MCP protocol types, JSON helpers, and MRTR data structures.
 *
 * This namespace contains transport-independent public types used by both the
 * client and server APIs.
 */
namespace CppMcp {

/**
 * @brief Selects a built-in or application-provided MCP transport.
 */
enum class TransportKind : uint8_t {
  /** Newline-delimited JSON-RPC over a child process's stdin/stdout. */
  Stdio,
  /** Stateless HTTP POST with JSON or request-scoped SSE responses. */
  StreamableHttp,
  /** Application-provided transport instance. */
  Custom,
};

// MCP JSON-RPC method names
// ---------------------------------------------------------------------------

/**
 * @brief Strongly typed names for standard MCP JSON-RPC methods.
 *
 * String-based APIs remain available for custom and extension methods; this
 * enum is the shared source of truth for the standard method names used by this
 * repo.
 */
enum class MethodNames : uint8_t {
  /**
   * `server/discover` request: stateless capability/version discovery
   * (SEP-2575).
   */
  ServerDiscover,
  /**
   * `completion/complete` request.
   */
  CompletionComplete,
  /**
   * `prompts/list` request.
   */
  PromptsList,
  /**
   * `prompts/get` request.
   */
  PromptsGet,
  /**
   * `resources/list` request.
   */
  ResourcesList,
  /**
   * `resources/templates/list` request.
   */
  ResourcesTemplatesList,
  /**
   * `resources/read` request.
   */
  ResourcesRead,
  /**
   * `tools/list` request.
   */
  ToolsList,
  /**
   * `tools/call` request.
   */
  ToolsCall,
  /**
   * `tasks/get` request (tasks extension).
   */
  TasksGet,
  /**
   * `tasks/update` request: supply inputResponses to an `input_required` task
   * (tasks extension).
   */
  TasksUpdate,
  /**
   * `tasks/cancel` request (tasks extension).
   */
  TasksCancel,
  /**
   * `sampling/createMessage` request. In the MRTR model this is not sent as a
   * server-initiated request; it appears as an `InputRequest` inside an
   * `InputRequiredResult` and is fulfilled by the client on retry.
   */
  SamplingCreateMessage,
  /**
   * `elicitation/create` request. MRTR input request type (not a standalone
   * server-to-client request).
   */
  ElicitationCreate,
  /** `roots/list` MRTR input request type. */
  RootsList,
  /**
   * `subscriptions/listen` request: open a long-lived notification stream
   * (SEP-2575).
   */
  SubscriptionsListen,
  /**
   * `notifications/cancelled` cancellation notification.
   */
  NotificationsCancelled,
  /**
   * `notifications/progress` progress notification.
   */
  NotificationsProgress,
  /**
   * `notifications/message` log message notification (SEP-2577).
   */
  NotificationsMessage,
  /**
   * `notifications/subscriptions/acknowledged` notification: first frame on a
   * `subscriptions/listen` stream.
   */
  NotificationsSubscriptionsAcknowledged,
  /**
   * `notifications/resources/list_changed` notification.
   */
  NotificationsResourcesListChanged,
  /**
   * `notifications/resources/updated` notification.
   */
  NotificationsResourcesUpdated,
  /**
   * `notifications/tools/list_changed` notification.
   */
  NotificationsToolsListChanged,
  /**
   * `notifications/prompts/list_changed` notification.
   */
  NotificationsPromptsListChanged,
  /**
   * `notifications/tasks` notification: full task state on a subscription
   * stream (tasks extension).
   */
  NotificationsTasks,
};

/**
 * @brief Converts a standard MCP method enum to its JSON-RPC method string.
 * @param method Typed method name.
 * @return Standard MCP method string, or an empty string for invalid input.
 */
const char *toString(MethodNames method);

// Protocol versions / headers
// ---------------------------------------------------------------------------

/** JSON-RPC version literal required in every MCP envelope. */
extern const char *const kJsonRpcVersion;

/** Default MCP protocol version used by this implementation. */
extern const char *const kDefaultMcpProtocolVersion;

/** Default `Implementation.version` when an application leaves it unset. */
extern const char *const kDefaultImplementationVersion;

/** Complete list of MCP protocol versions accepted by this build. */
extern const std::array<const char *, 1> kSupportedMcpProtocolVersions;

/**
 * @brief Tests whether a protocol version is supported by this implementation.
 * @param v Protocol version string.
 * @return True for supported MCP versions.
 */
bool isSupportedMcpProtocolVersion(const std::string &v);

// Common limits / defaults
// ---------------------------------------------------------------------------

/** Default pagination page size for list endpoints. */
extern const int kDefaultListPageSize;

/** Maximum values allowed in one `completion/complete` result. */
extern const size_t kMaxCompletionValues;

/** Default logical timeout in seconds for client-to-server requests. */
extern const double kDefaultRequestTimeoutSeconds;

// MCP capability keys (`server/discover` ServerCapabilities and per-request
// `_meta.io.modelcontextprotocol/clientCapabilities`).
// ---------------------------------------------------------------------------

/** Server/client capability key for Tools. */
extern const char *const kCapabilityTools;
/** Server/client capability key for Resources. */
extern const char *const kCapabilityResources;
/** Server/client capability key for Prompts. */
extern const char *const kCapabilityPrompts;
/** Client capability key for Roots. */
extern const char *const kCapabilityRoots;
/** Client capability key for Sampling. */
extern const char *const kCapabilitySampling;
/** Client capability key for Elicitation. */
extern const char *const kCapabilityElicitation;
/** Server capability key for Completion providers. */
extern const char *const kCapabilityCompletions;

// MCP content-block type discriminators
// ---------------------------------------------------------------------------

/**
 * @brief MCP content block `type` discriminator.
 */
enum class ContentType : uint8_t {
  /** UTF-8 text content block. */
  Text,
  /** Base64-encoded image content block. */
  Image,
  /** Base64-encoded audio content block. */
  Audio,
  /** Embedded resource content block. */
  Resource,
  /** Link to a separately readable resource. */
  ResourceLink,
  /** Sampling request for the model to invoke a Tool. */
  ToolUse,
  /** Sampling Tool result returned to the model. */
  ToolResult,
};

/**
 * @brief Converts a content block type to its MCP wire string.
 * @param type Typed content discriminator.
 * @return MCP wire string, or an empty string for invalid input.
 */
const char *toString(ContentType type);

/**
 * @brief Parses an MCP content block `type` string.
 * @param type Candidate wire discriminator.
 * @return The typed value, or std::nullopt for an unknown type.
 */
std::optional<ContentType> parseContentType(const std::string &type);

// MCP message roles
// ---------------------------------------------------------------------------

/**
 * @brief Converts a message role to its MCP wire string.
 * @param role Typed message role.
 * @return MCP wire string, or an empty string for invalid input.
 */
const char *toString(MessageRole role);

/**
 * @brief Parses an MCP message `role` string.
 * @param role Candidate wire role.
 * @return The typed value, or std::nullopt for an unknown role.
 */
std::optional<MessageRole> parseMessageRole(const std::string &role);

// MRTR elicitation discriminators
// ---------------------------------------------------------------------------

/** @brief How the client should present an elicitation request. */
enum class ElicitationMode : uint8_t {
  /** Collect non-sensitive primitive fields in a form. */
  Form,
  /** Direct the user to an external URL. */
  Url,
};

/**
 * @brief Converts an elicitation mode to its MCP wire string.
 * @param mode Typed elicitation mode.
 * @return `form` or `url`.
 */
const char *toString(ElicitationMode mode);

/**
 * @brief Parses an MCP elicitation mode.
 * @param mode Candidate wire value.
 * @return Typed mode, or nullopt when unknown.
 */
std::optional<ElicitationMode> parseElicitationMode(const std::string &mode);

/** @brief User action returned for an elicitation request. */
enum class ElicitationAction : uint8_t {
  /** The user supplied or confirmed the requested input. */
  Accept,
  /** The user explicitly declined. */
  Decline,
  /** The user dismissed the interaction without choosing. */
  Cancel,
};

/**
 * @brief Converts an elicitation action to its MCP wire string.
 * @param action Typed user action.
 * @return `accept`, `decline`, or `cancel`.
 */
const char *toString(ElicitationAction action);

/**
 * @brief Parses an MCP elicitation action.
 * @param action Candidate wire value.
 * @return Typed action, or nullopt when unknown.
 */
std::optional<ElicitationAction> parseElicitationAction(
    const std::string &action);

// Tasks extension: tool task support (SEP-2663)
// ---------------------------------------------------------------------------

/**
 * @brief Converts a task-support value to its MCP wire string
 * (`forbidden`/`optional`/`required`).
 * @param support Typed task-support policy.
 * @return MCP wire string, or an empty string for invalid input.
 */
const char *toString(TaskSupport support);

/**
 * @brief Parses an MCP `execution.taskSupport` string.
 * @param support Candidate wire policy.
 * @return The typed value, or std::nullopt for an unknown value.
 */
std::optional<TaskSupport> parseTaskSupport(const std::string &support);

// Completion reference kind (server/utilities/completion.md)
// ---------------------------------------------------------------------------

/**
 * @brief Converts a completion ref kind to its MCP `ref.type` wire string
 * (`ref/prompt` or `ref/resource`).
 * @param kind Typed reference kind.
 * @return MCP wire string, or an empty string for invalid input.
 */
const char *toString(CompletionRefKind kind);

/**
 * @brief Parses an MCP `CompleteRequest.ref.type` string.
 * @param type Candidate `ref.type` value.
 * @return The typed value, or std::nullopt for an unknown ref type.
 */
std::optional<CompletionRefKind> parseCompletionRefKind(
    const std::string &type);

// JSON-RPC envelope keys
// ---------------------------------------------------------------------------

/** JSON-RPC envelope member `jsonrpc`. */
extern const char *const kKeyJsonRpc;
/** JSON-RPC envelope member `method`. */
extern const char *const kKeyMethod;
/** JSON-RPC envelope member `params`. */
extern const char *const kKeyParams;
/** JSON-RPC response member `result`. */
extern const char *const kKeyResult;
/** JSON-RPC response member `error`. */
extern const char *const kKeyError;
/** JSON-RPC request/response member `id`. */
extern const char *const kKeyId;
/** JSON-RPC error member `code`. */
extern const char *const kKeyCode;
/** JSON-RPC error member `message`. */
extern const char *const kKeyMessage;
/** JSON-RPC error member `data`. */
extern const char *const kKeyData;
/** MCP extension metadata member `_meta`. */
extern const char *const kKeyMeta;
/** Request/progress member `progressToken`. */
extern const char *const kKeyProgressToken;
/** Pagination request member `cursor`. */
extern const char *const kKeyCursor;
/** Pagination result member `nextCursor`. */
extern const char *const kKeyNextCursor;

// MRTR (Multi Round-Trip Requests) result discriminator and fields
// ---------------------------------------------------------------------------

// `resultType` discriminator present on `tools/call` (and other MRTR-capable)
// results. `complete` is a normal finished result; `input_required` carries an
// InputRequiredResult with `inputRequests`/`requestState`.
/** Polymorphic MCP result discriminator member `resultType`. */
extern const char *const kKeyResultType;
/** Result discriminator for an ordinary completed result. */
extern const char *const kResultTypeComplete;
/** Result discriminator for an MRTR input request. */
extern const char *const kResultTypeInputRequired;
/** Result discriminator for a newly created Task. */
extern const char *const kResultTypeTask;
/** MRTR or Task member `inputRequests`. */
extern const char *const kKeyInputRequests;
/** MRTR retry or Task update member `inputResponses`. */
extern const char *const kKeyInputResponses;
/** Opaque ephemeral MRTR continuation member `requestState`. */
extern const char *const kKeyRequestState;

// Per-request `_meta` namespaced keys (SEP-2575 stateless model). Every request
// carries protocol version and client capabilities; client info and log level
// are optional.
/** Namespaced `_meta` key for the per-request MCP protocol version. */
extern const char *const kMetaProtocolVersion;
/** Namespaced `_meta` key for client implementation metadata. */
extern const char *const kMetaClientInfo;
/** Namespaced `_meta` key for per-request client capabilities. */
extern const char *const kMetaClientCapabilities;
/** Namespaced `_meta` key for the request's logging threshold. */
extern const char *const kMetaLogLevel;
/** Namespaced notification `_meta` key for a subscription request id. */
extern const char *const kMetaSubscriptionId;
/** Namespaced result `_meta` key for server implementation metadata. */
extern const char *const kMetaServerInfo;

// Tasks extension identifier (SEP-2663), declared under
// clientCapabilities.extensions / ServerCapabilities.extensions.
/** Official extension identifier for MCP Tasks. */
extern const char *const kExtensionTasks;

// Encoding helpers
// ---------------------------------------------------------------------------

/**
 * @brief Standard (RFC 4648) base64 encoder used for MCP binary content
 * (image/audio/blob data).
 * @param in Raw bytes stored in a string.
 * @return Canonical padded Base64 text.
 */
std::string base64Encode(const std::string &in);

/**
 * @brief Standard (RFC 4648) base64 decoder.
 * @param in Canonical padded Base64 text.
 * @param out Receives decoded bytes only on success.
 * @return True when the complete input is valid canonical Base64.
 */
bool base64Decode(const std::string &in, std::string &out);

/**
 * @brief URL-safe base64 (base64url, RFC 4648 §5) encoder: uses `-`/`_` instead
 * of `+`/`/` and omits padding characters.
 *
 * NOTE: This is NOT used for MCP Streamable HTTP routing headers. SEP-2243's
 * `=?base64?...?=` sentinel for `Mcp-Name`/`Mcp-Param-*` uses STANDARD base64
 * (`base64Encode`/`base64Decode`). base64url is retained for callers that need
 * URL-safe encoding for other purposes.
 * @param in Raw bytes stored in a string.
 * @return Unpadded Base64URL text.
 */
std::string base64UrlEncode(const std::string &in);

/**
 * @brief URL-safe base64 (base64url, RFC 4648 §5) decoder. Accepts unpadded
 * input with `-`/`_` URL-safe characters; rejects padded input or invalid
 * characters. Not used for SEP-2243 routing headers (see base64UrlEncode).
 * @param in Unpadded Base64URL text.
 * @param out Receives decoded bytes only on success.
 * @return True when the complete input is valid canonical Base64URL.
 */
bool base64UrlDecode(const std::string &in, std::string &out);

// JSON-RPC error codes
// ---------------------------------------------------------------------------

/**
 * @brief Standard JSON-RPC 2.0 Error Codes
 */
enum class JsonRpcErrorCode : std::int16_t {
  /** JSON text could not be parsed. */
  ParseError = -32700,
  /** Parsed JSON is not a valid JSON-RPC request. */
  InvalidRequest = -32600,
  /** No handler is registered for the requested method. */
  MethodNotFound = -32601,
  /** Method parameters fail protocol or schema validation. */
  InvalidParams = -32602,
  /** The receiver failed while processing a valid request. */
  InternalError = -32603,
  /** Implementation-defined server error base. */
  ServerError = -32000,
  /** SEP-2243 HTTP routing header/body mismatch. */
  HeaderMismatch = -32020,
  /** Request omitted a capability required by the selected method. */
  MissingRequiredClientCapability = -32021,
  /** Request declared an unsupported MCP protocol version. */
  UnsupportedProtocolVersion = -32022,
};

/**
 * @brief Converts a JSON-RPC error enum to its signed wire code.
 * @param code Typed JSON-RPC error.
 * @return Signed numeric wire code.
 */
int toInt(JsonRpcErrorCode code);

// Logging levels
// ---------------------------------------------------------------------------

/**
 * @brief Converts a log-level enum to its severity ordering integer.
 * @param level Typed log severity.
 * @return Integer from zero (`Emergency`) through seven (`Debug`).
 */
int toInt(LogLevel level);

/**
 * @brief Converts a log-level enum to its lowercase MCP wire string.
 * @param level Typed log severity.
 * @return Lowercase MCP logging-level string.
 */
const char *toString(LogLevel level);

/**
 * @brief Tests whether a string is a valid MCP logging level.
 * @param level Candidate lowercase MCP logging level.
 * @return True for one of the eight standard MCP levels.
 */
bool isValidLogLevel(const std::string &level);

/**
 * @brief Parses an MCP logging level string; defaults to Info when unknown.
 * @param level Candidate lowercase MCP logging level.
 * @return Parsed severity, or `Info` when unknown.
 */
LogLevel parseLogLevel(const std::string &level);

}  // namespace CppMcp
