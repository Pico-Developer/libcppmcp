// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace CppMcp {

/**
 * @brief JSON-RPC request identifier.
 *
 * MCP accepts only signed integer and string identifiers. JSON null is not a
 * request identifier; use `std::optional<RequestId>` when absence is allowed.
 */
struct RequestId {
  /** Signed integer, unsigned integer, or string identifier value. */
  std::variant<std::int64_t, std::uint64_t, std::string> value =
      std::int64_t{0};
};

/**
 * @brief Token used to correlate progress notifications.
 *
 * MCP accepts signed integer and string progress tokens. Use
 * `std::optional<ProgressToken>` when no progress was requested.
 */
struct ProgressToken {
  /** Signed integer, unsigned integer, or string token value. */
  std::variant<std::int64_t, std::uint64_t, std::string> value =
      std::int64_t{0};
};

/**
 * @brief Which MCP completion reference kind a request addresses.
 */
enum class CompletionRefKind : std::uint8_t {
  /** Completion reference is a Prompt name. */
  Prompt,
  /** Completion reference is a Resource Template URI. */
  Resource,
};

/**
 * @brief Whether a Tool opts into task-augmented execution (SEP-2663).
 */
enum class TaskSupport : std::uint8_t {
  /** Never run as a Task. */
  Forbidden,
  /** Run as a Task when the client declared Tasks support. */
  Optional,
  /** Require Tasks support. */
  Required,
};

/**
 * @brief MCP log levels ordered by severity (lower is more severe).
 */
enum class LogLevel : std::uint8_t {
  /** System is unusable. */
  Emergency = 0,
  /** Immediate action is required. */
  Alert = 1,
  /** Critical condition. */
  Critical = 2,
  /** Error condition. */
  Error = 3,
  /** Warning condition. */
  Warning = 4,
  /** Normal but significant condition. */
  Notice = 5,
  /** Informational message. */
  Info = 6,
  /** Debug-level detail. */
  Debug = 7,
};

/**
 * @brief Sender or recipient role for MCP messages and annotations.
 */
enum class MessageRole : std::uint8_t {
  /** Human/client-authored content. */
  User,
  /** Model/assistant-authored content. */
  Assistant,
};

/**
 * @brief Generic MCP annotations shared by resources and content blocks.
 */
struct Annotations {
  /** Optional target audiences. */
  std::vector<MessageRole> audience;
  /** Optional priority in the MCP range [0.0, 1.0]. */
  std::optional<double> priority;
  /** Optional ISO 8601 last-modified timestamp. */
  std::optional<std::string> lastModified;
};

/**
 * @brief MCP Tool behavior annotations.
 */
struct ToolAnnotations {
  /** Optional user-facing action title. */
  std::optional<std::string> title;
  /** True when the Tool should not mutate external state. */
  std::optional<bool> readOnlyHint;
  /** True when the Tool may destructively mutate state. */
  std::optional<bool> destructiveHint;
  /** True when repeated calls have equivalent effects. */
  std::optional<bool> idempotentHint;
  /** True when the Tool interacts with external systems. */
  std::optional<bool> openWorldHint;
};

/**
 * @brief Intended background theme for an MCP icon.
 */
enum class IconTheme : std::uint8_t {
  /** Icon is intended for a light background. */
  Light,
  /** Icon is intended for a dark background. */
  Dark,
};

/**
 * @brief Optionally sized icon displayed by a client.
 */
struct Icon {
  /** Required icon URI, including supported data URIs. */
  std::string src;
  /** Optional MIME type override. */
  std::optional<std::string> mimeType;
  /** Optional `WxH` sizes or `any`. */
  std::vector<std::string> sizes;
  /** Optional preferred background theme. */
  std::optional<IconTheme> theme;
};

/**
 * @brief Describes an MCP client or server implementation.
 */
struct Implementation {
  /** Required implementation name. */
  std::string name;
  /** Implementation version; defaults to "0.0.1" when left unset. */
  std::string version;
  /** Optional UI display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Optional implementation website URI. */
  std::optional<std::string> websiteUrl;
  /** Optional implementation icons. */
  std::vector<Icon> icons;

  Implementation();
};

/**
 * @brief Declared deprecated sampling features.
 */
struct ClientSamplingCapabilities {
  /** Optional context-inclusion capability settings. */
  std::optional<std::string> context_jsonObj;
  /** Optional sampling Tool-use capability settings. */
  std::optional<std::string> tools_jsonObj;
  /** Unknown future sampling members preserved by name. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief Declared elicitation presentation modes.
 */
struct ClientElicitationCapabilities {
  /** Optional Form-mode capability settings. */
  std::optional<std::string> form_jsonObj;
  /** Optional URL-mode capability settings. */
  std::optional<std::string> url_jsonObj;
  /** Unknown future elicitation members preserved by name. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief Capabilities declared by an MCP client.
 *
 * Presence of an optional member declares that capability. Extension and
 * experimental settings are JSON objects. Unknown future top-level capability
 * values are preserved in `additional`.
 */
struct ClientCapabilities {
  /** Deprecated roots capability settings. */
  std::optional<std::string> roots_jsonObj;
  /** Deprecated sampling capability settings. */
  std::optional<ClientSamplingCapabilities> sampling;
  /** Elicitation capability settings. */
  std::optional<ClientElicitationCapabilities> elicitation;
  /** Experimental capability settings keyed by application name. */
  std::map<std::string, std::string> experimental_jsonObj;
  /** MCP extension settings keyed by prefixed extension identifier. */
  std::map<std::string, std::string> extensions_jsonObj;
  /** Unknown future top-level capability values. */
  std::map<std::string, std::string> additional_jsonval;

  /**
   * @brief Tests whether a top-level capability is declared.
   * @param key Capability key.
   * @return True when the named capability is present.
   */
  bool has(const char *key) const;
  /**
   * @brief Tests whether one MCP extension is declared.
   * @param id Prefixed extension identifier.
   * @return True when the extension is present.
   */
  bool hasExtension(const std::string &id) const;
  /**
   * @brief Reports roots support.
   * @return True when the deprecated roots capability is declared.
   */
  bool supportsRoots() const;
  /**
   * @brief Reports sampling support.
   * @return True when the deprecated sampling capability is declared.
   */
  bool supportsSampling() const;
  /**
   * @brief Reports sampling Tool-use support.
   * @return True when `sampling.tools` is declared.
   */
  bool supportsSamplingTools() const;
  /**
   * @brief Reports elicitation support.
   * @return True when the elicitation capability is declared.
   */
  bool supportsElicitation() const;
  /**
   * @brief Reports Form-mode elicitation support.
   *
   * An empty elicitation capability object declares Form mode for compatibility
   * with the MCP capability rules.
   * @return True when Form-mode elicitation is declared.
   */
  bool supportsFormElicitation() const;
  /**
   * @brief Reports URL-mode elicitation support.
   * @return True when `elicitation.url` is declared.
   */
  bool supportsUrlElicitation() const;
  /**
   * @brief Reports Tasks extension support.
   * @return True when `io.modelcontextprotocol/tasks` is declared.
   */
  bool supportsTasks() const;
};

/**
 * @brief Common per-call context for Tools, Prompts, and Resources.
 *
 * Surface-specific arguments are intentionally passed separately to callbacks:
 * Tools receive a serialized JSON object string, Prompts receive a string map,
 * and Resources have no arguments. This context carries only request identity,
 * progress, authentication, MRTR retry state, and client capabilities.
 */
struct InputContext {
  /**
   * Request-id stream key for inline notifications/progress.
   *
   * Empty when no response stream is available; never a protocol session id.
   */
  std::string streamKey;
  /** Authenticated principal, or empty for anonymous calls. */
  std::string principal;
  /** Current JSON-RPC request id, or Task id during Task execution. */
  std::optional<RequestId> requestId;
  /** Client-supplied progress token for ordinary request execution. */
  std::optional<ProgressToken> progressToken;
  /** Fulfilled MRTR values keyed by the original input-request keys. */
  std::map<std::string, std::string> inputResponses_jsonObj;
  /** Opaque MRTR continuation value echoed by the client. */
  std::optional<std::string> requestState;
  /** Per-request snapshot of declared client capabilities. */
  ClientCapabilities clientCapabilities;

  /**
   * @brief Returns the fulfilled serialized input response object for `key`.
   * @param key Server-assigned input-request key.
   * @return Pointer into `inputResponses_jsonObj`, or nullptr when absent.
   */
  const std::string *findInputResponseJsonObj(const std::string &key) const;
};

/**
 * @brief JSON-RPC error returned by an extension-defined method handler.
 */
struct JsonRpcError {
  /** Standard or implementation-defined JSON-RPC error code. */
  std::int32_t code = -32603;
  /** Human-readable error message. */
  std::string message;
  /** Optional arbitrary serialized error data. */
  std::optional<std::string> data_jsonval;
};

/**
 * @brief Candidate values returned by `completion/complete`.
 */
struct CompletionResult {
  /** Ranked completion strings; the server caps wire output at 100 values. */
  std::vector<std::string> values;
  /** Optional total number of available matches before the cap. */
  std::optional<std::int64_t> total;
  /** Optional explicit indication of additional matches. */
  std::optional<bool> hasMore;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Server capability with optional list-change notifications.
 */
struct ListChangedCapability {
  /** Optional list-change support flag. */
  std::optional<bool> listChanged;
  /** Unknown future capability members. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief Server Resource capability.
 */
struct ResourceCapability {
  /** Optional Resource subscription support flag. */
  std::optional<bool> subscribe;
  /** Optional Resource list-change support flag. */
  std::optional<bool> listChanged;
  /** Unknown future capability members. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief Capabilities advertised by an MCP server.
 */
struct ServerCapabilities {
  /** Deprecated logging capability settings. */
  std::optional<std::string> logging_jsonObj;
  /** Completion capability settings. */
  std::optional<std::string> completions_jsonObj;
  /** Prompt capability settings. */
  std::optional<ListChangedCapability> prompts;
  /** Resource capability settings. */
  std::optional<ResourceCapability> resources;
  /** Tool capability settings. */
  std::optional<ListChangedCapability> tools;
  /** Experimental capability settings. */
  std::map<std::string, std::string> experimental_jsonObj;
  /** MCP extension settings. */
  std::map<std::string, std::string> extensions_jsonObj;
  /** Unknown future top-level capability values. */
  std::map<std::string, std::string> additional_jsonval;

  /**
   * @brief Tests whether a top-level capability is declared.
   * @param key Capability key.
   * @return True when the named capability is present.
   */
  bool has(const char *key) const;
  /**
   * @brief Tests whether one MCP extension is declared.
   * @param id Prefixed extension identifier.
   * @return True when the extension is present.
   */
  bool hasExtension(const std::string &id) const;
};

/**
 * @brief UTF-8 text supplied to or from a model.
 */
struct TextContent {
  /** UTF-8 text. */
  std::string text;
  /** Optional client annotations. */
  std::optional<Annotations> annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Base64-encoded image supplied to or from a model.
 */
struct ImageContent {
  /** Standard-base64 encoded image bytes. */
  std::string data;
  /** Image MIME type. */
  std::string mimeType;
  /** Optional client annotations. */
  std::optional<Annotations> annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Base64-encoded audio supplied to or from a model.
 */
struct AudioContent {
  /** Standard-base64 encoded audio bytes. */
  std::string data;
  /** Audio MIME type. */
  std::string mimeType;
  /** Optional client annotations. */
  std::optional<Annotations> annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Text contents of a readable Resource.
 */
struct TextResourceContents {
  /** Required Resource URI. */
  std::string uri;
  /** UTF-8 Resource text. */
  std::string text;
  /** Optional Resource MIME type. */
  std::optional<std::string> mimeType;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Binary contents of a readable Resource.
 */
struct BlobResourceContents {
  /** Required Resource URI. */
  std::string uri;
  /** Standard-base64 encoded Resource bytes. */
  std::string blob;
  /** Optional Resource MIME type. */
  std::optional<std::string> mimeType;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Text or binary Resource contents.
 */
struct ResourceContents {
  /** Active text or blob Resource content. */
  std::variant<TextResourceContents, BlobResourceContents> value;

  /**
   * @brief Builds text Resource contents.
   * @param uri Resource URI.
   * @param text UTF-8 Resource text.
   * @param mimeType Optional MIME type.
   * @return Text Resource contents.
   */
  static ResourceContents makeText(
      std::string uri, std::string text,
      std::optional<std::string> mimeType = std::nullopt);
  /**
   * @brief Builds binary Resource contents.
   * @param uri Resource URI.
   * @param blob Standard-base64 encoded bytes.
   * @param mimeType Optional MIME type.
   * @return Binary Resource contents.
   */
  static ResourceContents makeBlob(
      std::string uri, std::string blob,
      std::optional<std::string> mimeType = std::nullopt);
};

/**
 * @brief Link to a Resource the server can read separately.
 */
struct ResourceLink {
  /** Required programmatic Resource name. */
  std::string name;
  /** Required Resource URI. */
  std::string uri;
  /** Optional UI title. */
  std::optional<std::string> title;
  /** Optional Resource description. */
  std::optional<std::string> description;
  /** Optional MIME type. */
  std::optional<std::string> mimeType;
  /** Optional raw content size in bytes. */
  std::optional<std::uint64_t> size;
  /** Optional display icons. */
  std::vector<Icon> icons;
  /** Optional client annotations. */
  std::optional<Annotations> annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Resource contents embedded directly in a result.
 */
struct EmbeddedResource {
  /** Embedded text or blob contents. */
  ResourceContents resource;
  /** Optional client annotations. */
  std::optional<Annotations> annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Canonical MCP content-block union.
 */
struct ContentBlock {
  /** Active standard content-block value. */
  std::variant<TextContent, ImageContent, AudioContent, ResourceLink,
               EmbeddedResource>
      value;

  /**
   * @brief Builds a text content block.
   * @param text UTF-8 text.
   * @return Text content block.
   */
  static ContentBlock makeText(std::string text);
};

/**
 * @brief One message in a `prompts/get` result.
 */
struct PromptMessage {
  /** Message author. */
  MessageRole role = MessageRole::User;
  /** One standard MCP content block. */
  ContentBlock content;
};

/**
 * @brief Completed `tools/call` result.
 */
struct CallToolResult {
  /** Unstructured result content blocks. */
  std::vector<ContentBlock> content;
  /** Optional arbitrary structured result JSON value. */
  std::optional<std::string> structuredContent_jsonval;
  /** Whether the Tool reported an application-level error. */
  bool isError = false;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;

  /**
   * @brief Builds a Tool result containing one text content block.
   * @param text Human/model-readable text.
   * @param structured_content_jsonval Optional serialized structured JSON
   * value.
   * @param isError Whether this is an application-level Tool error.
   * @return Completed typed Tool result.
   */
  static CallToolResult makeText(
      std::string text,
      std::optional<std::string> structured_content_jsonval = std::nullopt,
      bool isError = false);
};

/**
 * @brief Completed `prompts/get` result.
 */
struct GetPromptResult {
  /** Optional description of the generated prompt. */
  std::optional<std::string> description;
  /** Generated prompt messages. */
  std::vector<PromptMessage> messages;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Intended cache visibility for an MCP result.
 */
enum class CacheScope : std::uint8_t {
  /** Result can be reused across authorization contexts. */
  Public,
  /** Result can be reused only in the same authorization context. */
  Private,
};

/**
 * @brief Completed `resources/read` result.
 */
struct ReadResourceResult {
  /** Resource content items. */
  std::vector<ResourceContents> contents;
  /** Cache lifetime hint in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Prompt or Resource Template reference used by completion requests.
 */
struct CompletionReference {
  /** Whether `value` is a Prompt name or Resource Template URI. */
  CompletionRefKind kind = CompletionRefKind::Prompt;
  /** Prompt name or RFC 6570 Resource Template URI. */
  std::string value;
};

/**
 * @brief Notification categories requested through `subscriptions/listen`.
 *
 * Core filters are represented directly. `taskIds` belongs to the
 * `io.modelcontextprotocol/tasks` extension. Unknown extension filter values
 * are preserved in `additional`.
 */
struct SubscriptionFilter {
  /** Optional Tool-list notification preference. */
  std::optional<bool> toolsListChanged;
  /** Optional Prompt-list notification preference. */
  std::optional<bool> promptsListChanged;
  /** Optional Resource-list notification preference. */
  std::optional<bool> resourcesListChanged;
  /** Concrete Resource URIs whose updates should be delivered. */
  std::vector<std::string> resourceSubscriptions;
  /** Task ids whose SEP-2663 status notifications should be delivered. */
  std::vector<std::string> taskIds;
  /** Unknown extension filter fields. */
  std::map<std::string, std::string> additional_jsonval;
};

/**
 * @brief One Prompt argument advertised by `prompts/list`.
 */
struct PromptArgumentDefinition {
  /** Programmatic argument name. */
  std::string name;
  /** Optional display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Whether the argument is required. */
  bool required = false;
};

/**
 * @brief One Tool advertised by `tools/list`.
 */
struct ToolDefinition {
  /** Programmatic Tool name. */
  std::string name;
  /** Optional display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Optional display icons. */
  std::vector<Icon> icons;
  /** Required Tool argument JSON Schema. */
  std::string inputSchema_jsonObj = "{}";
  /** Optional structured-output JSON Schema. */
  std::optional<std::string> outputSchema_jsonObj;
  /** Optional Tool behavior hints. */
  ToolAnnotations annotations;
  /** Optional Task execution policy. */
  std::optional<TaskSupport> taskSupport;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief One Resource advertised by `resources/list`.
 */
struct ResourceDefinition {
  /** Resource URI. */
  std::string uri;
  /** Programmatic Resource name. */
  std::string name;
  /** Optional display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Optional MIME type. */
  std::optional<std::string> mimeType;
  /** Optional display icons. */
  std::vector<Icon> icons;
  /** Optional generic annotations. */
  Annotations annotations;
  /** Optional raw content size in bytes. */
  std::optional<std::uint64_t> size;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief One RFC 6570 Resource Template advertised by
 * `resources/templates/list`.
 */
struct ResourceTemplateDefinition {
  /** RFC 6570 URI template. */
  std::string uriTemplate;
  /** Programmatic template name. */
  std::string name;
  /** Optional display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Optional shared MIME type. */
  std::optional<std::string> mimeType;
  /** Optional display icons. */
  std::vector<Icon> icons;
  /** Optional generic annotations. */
  Annotations annotations;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief One Prompt advertised by `prompts/list`.
 */
struct PromptDefinition {
  /** Programmatic Prompt name. */
  std::string name;
  /** Optional display title. */
  std::optional<std::string> title;
  /** Optional human-readable description. */
  std::optional<std::string> description;
  /** Optional display icons. */
  std::vector<Icon> icons;
  /** Prompt argument definitions. */
  std::vector<PromptArgumentDefinition> arguments;
  /** Optional application metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `server/discover` result.
 */
struct DiscoveryResult {
  /** Supported MCP protocol versions. */
  std::vector<std::string> supportedVersions;
  /** Server capability snapshot. */
  ServerCapabilities capabilities;
  /** Optional server guidance. */
  std::optional<std::string> instructions;
  /** Optional server implementation metadata from result `_meta`. */
  std::optional<Implementation> serverInfo;
  /** Cache lifetime in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Complete result metadata, including standard and extension fields. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `tools/list` result.
 */
struct ListToolsResult {
  /** Tool definitions in wire order. */
  std::vector<ToolDefinition> tools;
  /** Optional pagination cursor. */
  std::optional<std::string> nextCursor;
  /** Cache lifetime in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `resources/list` result.
 */
struct ListResourcesResult {
  /** Resource definitions in wire order. */
  std::vector<ResourceDefinition> resources;
  /** Optional pagination cursor. */
  std::optional<std::string> nextCursor;
  /** Cache lifetime in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `resources/templates/list` result.
 */
struct ListResourceTemplatesResult {
  /** Resource Template definitions in wire order. */
  std::vector<ResourceTemplateDefinition> resourceTemplates;
  /** Optional pagination cursor. */
  std::optional<std::string> nextCursor;
  /** Cache lifetime in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `prompts/list` result.
 */
struct ListPromptsResult {
  /** Prompt definitions in wire order. */
  std::vector<PromptDefinition> prompts;
  /** Optional pagination cursor. */
  std::optional<std::string> nextCursor;
  /** Cache lifetime in milliseconds. */
  std::uint64_t ttlMs = 0;
  /** Cache visibility. */
  CacheScope cacheScope = CacheScope::Private;
  /** Optional result metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed `notifications/progress` data.
 */
struct ProgressNotification {
  /** Correlation token from the original request. */
  ProgressToken token;
  /** Current monotonically increasing progress value. */
  double progress = 0.0;
  /** Optional total. */
  std::optional<double> total;
  /** Optional human-readable status. */
  std::optional<std::string> message;
  /** Optional notification metadata. */
  std::optional<std::string> meta_jsonObj;
};

/**
 * @brief Typed deprecated `notifications/message` data.
 */
struct LogMessageNotification {
  /** Typed log severity. */
  LogLevel level = LogLevel::Info;
  /** Optional logger name. */
  std::optional<std::string> logger;
  /** Arbitrary log payload. */
  std::string data_jsonval = "null";
  /** Optional notification metadata. */
  std::optional<std::string> meta_jsonObj;
};

}  // namespace CppMcp
