// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "common/MCPDefines.h"

namespace CppMcp {

namespace {
const char *const kProtocolVersion20260728 = "2026-07-28";
}

const char *const kJsonRpcVersion = "2.0";
const char *const kDefaultMcpProtocolVersion = kProtocolVersion20260728;
const char *const kDefaultImplementationVersion = "0.0.1";
const std::array<const char *, 1> kSupportedMcpProtocolVersions = {
    kProtocolVersion20260728,
};
const int kDefaultListPageSize = 50;
const size_t kMaxCompletionValues = 100;
const double kDefaultRequestTimeoutSeconds = 8.0;

const char *const kCapabilityTools = "tools";
const char *const kCapabilityResources = "resources";
const char *const kCapabilityPrompts = "prompts";
const char *const kCapabilityRoots = "roots";
const char *const kCapabilitySampling = "sampling";
const char *const kCapabilityElicitation = "elicitation";
const char *const kCapabilityCompletions = "completions";

const char *const kKeyJsonRpc = "jsonrpc";
const char *const kKeyMethod = "method";
const char *const kKeyParams = "params";
const char *const kKeyResult = "result";
const char *const kKeyError = "error";
const char *const kKeyId = "id";
const char *const kKeyCode = "code";
const char *const kKeyMessage = "message";
const char *const kKeyData = "data";
const char *const kKeyMeta = "_meta";
const char *const kKeyProgressToken = "progressToken";
const char *const kKeyCursor = "cursor";
const char *const kKeyNextCursor = "nextCursor";

const char *const kKeyResultType = "resultType";
const char *const kResultTypeComplete = "complete";
const char *const kResultTypeInputRequired = "input_required";
const char *const kResultTypeTask = "task";
const char *const kKeyInputRequests = "inputRequests";
const char *const kKeyInputResponses = "inputResponses";
const char *const kKeyRequestState = "requestState";

const char *const kMetaProtocolVersion =
    "io.modelcontextprotocol/protocolVersion";
const char *const kMetaClientInfo = "io.modelcontextprotocol/clientInfo";
const char *const kMetaClientCapabilities =
    "io.modelcontextprotocol/clientCapabilities";
const char *const kMetaLogLevel = "io.modelcontextprotocol/logLevel";
const char *const kMetaSubscriptionId =
    "io.modelcontextprotocol/subscriptionId";
const char *const kMetaServerInfo = "io.modelcontextprotocol/serverInfo";
const char *const kExtensionTasks = "io.modelcontextprotocol/tasks";

int toInt(JsonRpcErrorCode code) { return static_cast<int>(code); }

int toInt(LogLevel level) { return static_cast<int>(level); }

const char *toString(LogLevel level) {
  switch (level) {
    case LogLevel::Emergency:
      return "emergency";
    case LogLevel::Alert:
      return "alert";
    case LogLevel::Critical:
      return "critical";
    case LogLevel::Error:
      return "error";
    case LogLevel::Warning:
      return "warning";
    case LogLevel::Notice:
      return "notice";
    case LogLevel::Info:
      return "info";
    case LogLevel::Debug:
      return "debug";
  }
  return "";
}

const char *toString(ContentType type) {
  switch (type) {
    case ContentType::Text:
      return "text";
    case ContentType::Image:
      return "image";
    case ContentType::Audio:
      return "audio";
    case ContentType::Resource:
      return "resource";
    case ContentType::ResourceLink:
      return "resource_link";
    case ContentType::ToolUse:
      return "tool_use";
    case ContentType::ToolResult:
      return "tool_result";
  }
  return "";
}

std::optional<ContentType> parseContentType(const std::string &type) {
  if (type == "text") {
    return ContentType::Text;
  }
  if (type == "image") {
    return ContentType::Image;
  }
  if (type == "audio") {
    return ContentType::Audio;
  }
  if (type == "resource") {
    return ContentType::Resource;
  }
  if (type == "resource_link") {
    return ContentType::ResourceLink;
  }
  if (type == "tool_use") {
    return ContentType::ToolUse;
  }
  if (type == "tool_result") {
    return ContentType::ToolResult;
  }
  return std::nullopt;
}

const char *toString(MessageRole role) {
  switch (role) {
    case MessageRole::User:
      return "user";
    case MessageRole::Assistant:
      return "assistant";
  }
  return "";
}

std::optional<MessageRole> parseMessageRole(const std::string &role) {
  if (role == "user") {
    return MessageRole::User;
  }
  if (role == "assistant") {
    return MessageRole::Assistant;
  }
  return std::nullopt;
}

const char *toString(ElicitationMode mode) {
  switch (mode) {
    case ElicitationMode::Form:
      return "form";
    case ElicitationMode::Url:
      return "url";
  }
  return "";
}

std::optional<ElicitationMode> parseElicitationMode(const std::string &mode) {
  if (mode == "form") {
    return ElicitationMode::Form;
  }
  if (mode == "url") {
    return ElicitationMode::Url;
  }
  return std::nullopt;
}

const char *toString(ElicitationAction action) {
  switch (action) {
    case ElicitationAction::Accept:
      return "accept";
    case ElicitationAction::Decline:
      return "decline";
    case ElicitationAction::Cancel:
      return "cancel";
  }
  return "";
}

std::optional<ElicitationAction> parseElicitationAction(
    const std::string &action) {
  if (action == "accept") {
    return ElicitationAction::Accept;
  }
  if (action == "decline") {
    return ElicitationAction::Decline;
  }
  if (action == "cancel") {
    return ElicitationAction::Cancel;
  }
  return std::nullopt;
}

const char *toString(TaskSupport support) {
  switch (support) {
    case TaskSupport::Forbidden:
      return "forbidden";
    case TaskSupport::Optional:
      return "optional";
    case TaskSupport::Required:
      return "required";
  }
  return "";
}

std::optional<TaskSupport> parseTaskSupport(const std::string &support) {
  if (support == "forbidden") {
    return TaskSupport::Forbidden;
  }
  if (support == "optional") {
    return TaskSupport::Optional;
  }
  if (support == "required") {
    return TaskSupport::Required;
  }
  return std::nullopt;
}

const char *toString(CompletionRefKind kind) {
  switch (kind) {
    case CompletionRefKind::Prompt:
      return "ref/prompt";
    case CompletionRefKind::Resource:
      return "ref/resource";
  }
  return "";
}

std::optional<CompletionRefKind> parseCompletionRefKind(
    const std::string &type) {
  if (type == "ref/prompt") {
    return CompletionRefKind::Prompt;
  }
  if (type == "ref/resource") {
    return CompletionRefKind::Resource;
  }
  return std::nullopt;
}

const char *toString(MethodNames method) {
  switch (method) {
    case MethodNames::ServerDiscover:
      return "server/discover";
    case MethodNames::CompletionComplete:
      return "completion/complete";
    case MethodNames::PromptsList:
      return "prompts/list";
    case MethodNames::PromptsGet:
      return "prompts/get";
    case MethodNames::ResourcesList:
      return "resources/list";
    case MethodNames::ResourcesTemplatesList:
      return "resources/templates/list";
    case MethodNames::ResourcesRead:
      return "resources/read";
    case MethodNames::ToolsList:
      return "tools/list";
    case MethodNames::ToolsCall:
      return "tools/call";
    case MethodNames::TasksGet:
      return "tasks/get";
    case MethodNames::TasksUpdate:
      return "tasks/update";
    case MethodNames::TasksCancel:
      return "tasks/cancel";
    case MethodNames::SamplingCreateMessage:
      return "sampling/createMessage";
    case MethodNames::ElicitationCreate:
      return "elicitation/create";
    case MethodNames::RootsList:
      return "roots/list";
    case MethodNames::SubscriptionsListen:
      return "subscriptions/listen";
    case MethodNames::NotificationsCancelled:
      return "notifications/cancelled";
    case MethodNames::NotificationsProgress:
      return "notifications/progress";
    case MethodNames::NotificationsMessage:
      return "notifications/message";
    case MethodNames::NotificationsSubscriptionsAcknowledged:
      return "notifications/subscriptions/acknowledged";
    case MethodNames::NotificationsResourcesListChanged:
      return "notifications/resources/list_changed";
    case MethodNames::NotificationsResourcesUpdated:
      return "notifications/resources/updated";
    case MethodNames::NotificationsToolsListChanged:
      return "notifications/tools/list_changed";
    case MethodNames::NotificationsPromptsListChanged:
      return "notifications/prompts/list_changed";
    case MethodNames::NotificationsTasks:
      return "notifications/tasks";
  }
  return "";
}

bool isSupportedMcpProtocolVersion(const std::string &v) {
  return v == kProtocolVersion20260728;
}

std::string base64Encode(const std::string &in) {
  static const char *kTable =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((in.size() + 2) / 3) * 4);

  size_t i = 0;
  while (i + 3 <= in.size()) {
    const unsigned char a = static_cast<unsigned char>(in[i++]);
    const unsigned char b = static_cast<unsigned char>(in[i++]);
    const unsigned char c = static_cast<unsigned char>(in[i++]);
    out.push_back(kTable[(a >> 2) & 0x3F]);
    out.push_back(kTable[((a & 0x03) << 4) | ((b >> 4) & 0x0F)]);
    out.push_back(kTable[((b & 0x0F) << 2) | ((c >> 6) & 0x03)]);
    out.push_back(kTable[c & 0x3F]);
  }

  const size_t rem = in.size() - i;
  if (rem == 1) {
    const unsigned char a = static_cast<unsigned char>(in[i]);
    out.push_back(kTable[(a >> 2) & 0x3F]);
    out.push_back(kTable[((a & 0x03) << 4) & 0x3F]);
    out.push_back('=');
    out.push_back('=');
  } else if (rem == 2) {
    const unsigned char a = static_cast<unsigned char>(in[i++]);
    const unsigned char b = static_cast<unsigned char>(in[i]);
    out.push_back(kTable[(a >> 2) & 0x3F]);
    out.push_back(kTable[((a & 0x03) << 4) | ((b >> 4) & 0x0F)]);
    out.push_back(kTable[((b & 0x0F) << 2) & 0x3F]);
    out.push_back('=');
  }
  return out;
}

bool isValidLogLevel(const std::string &level) {
  // MCP 2026-07-28 carries the requested log level in per-request `_meta`; only
  // the LoggingLevel enum values listed by the spec are valid.
  return level == "emergency" || level == "alert" || level == "critical" ||
         level == "error" || level == "warning" || level == "notice" ||
         level == "info" || level == "debug";
}

LogLevel parseLogLevel(const std::string &level) {
  if (level == "emergency") {
    return LogLevel::Emergency;
  }
  if (level == "alert") {
    return LogLevel::Alert;
  }
  if (level == "critical") {
    return LogLevel::Critical;
  }
  if (level == "error") {
    return LogLevel::Error;
  }
  if (level == "warning") {
    return LogLevel::Warning;
  }
  if (level == "notice") {
    return LogLevel::Notice;
  }
  if (level == "info") {
    return LogLevel::Info;
  }
  if (level == "debug") {
    return LogLevel::Debug;
  }
  return LogLevel::Info;
}

namespace {
// Decode a single standard base64 alphabet character to its 6-bit value, or -1.
int base64CharValue(unsigned char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}
}  // namespace

bool base64Decode(const std::string &in, std::string &out) {
  out.clear();
  if (in.size() % 4 != 0) {
    return false;
  }
  out.reserve((in.size() / 4) * 3);

  for (size_t offset = 0; offset < in.size(); offset += 4) {
    const bool final_block = offset + 4 == in.size();
    const int first = base64CharValue(static_cast<unsigned char>(in[offset]));
    const int second =
        base64CharValue(static_cast<unsigned char>(in[offset + 1]));
    if (first < 0 || second < 0) {
      out.clear();
      return false;
    }

    out.push_back(static_cast<char>((first << 2) | (second >> 4)));
    if (in[offset + 2] == '=') {
      if (!final_block || in[offset + 3] != '=' || (second & 0x0F) != 0) {
        out.clear();
        return false;
      }
      continue;
    }

    const int third =
        base64CharValue(static_cast<unsigned char>(in[offset + 2]));
    if (third < 0) {
      out.clear();
      return false;
    }
    out.push_back(static_cast<char>(((second & 0x0F) << 4) | (third >> 2)));
    if (in[offset + 3] == '=') {
      if (!final_block || (third & 0x03) != 0) {
        out.clear();
        return false;
      }
      continue;
    }

    const int fourth =
        base64CharValue(static_cast<unsigned char>(in[offset + 3]));
    if (fourth < 0) {
      out.clear();
      return false;
    }
    out.push_back(static_cast<char>(((third & 0x03) << 6) | fourth));
  }
  return true;
}

std::string base64UrlEncode(const std::string &in) {
  std::string out = base64Encode(in);
  // Translate to URL-safe alphabet
  for (char &c : out) {
    if (c == '+') {
      c = '-';
    } else if (c == '/') {
      c = '_';
    }
  }
  // Strip padding characters (base64url uses no padding per RFC 4648 §5)
  while (!out.empty() && out.back() == '=') {
    out.pop_back();
  }
  return out;
}

bool base64UrlDecode(const std::string &in, std::string &out) {
  // Translate URL-safe alphabet to standard, then re-pad to a multiple of 4.
  std::string normalized;
  normalized.reserve(in.size() + 3);
  for (const char c : in) {
    if (c == '-') {
      normalized.push_back('+');
    } else if (c == '_') {
      normalized.push_back('/');
    } else if (c == '=') {
      return false;  // base64url is unpadded; explicit padding is invalid.
    } else {
      normalized.push_back(c);
    }
  }
  switch (normalized.size() % 4) {
    case 0:
      break;
    case 2:
      normalized += "==";
      break;
    case 3:
      normalized += "=";
      break;
    default:
      return false;  // Length 1 mod 4 is impossible for valid base64url.
  }
  return base64Decode(normalized, out);
}

}  // namespace CppMcp
