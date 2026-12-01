# Chapter 04 — Optional Event Data Helpers

`ClientEvent::data_jsonval` is an ordinary string containing one complete JSON
value. This keeps the event model independent of any JSON library:

```cpp
std::cout << event.data_jsonval << '\n';
```

Most applications should not parse every standard response themselves. The
optional helper headers under `client/helper` validate standard MCP shapes and
return owned C++ values.

---

## 1. Raw data and typed helpers

```mermaid
flowchart LR
    Event["const ClientEvent&"] --> Raw["event.data_jsonval"]
    Event --> Helper["Feature helper"]
    Helper --> Typed["owned typed model"]
    Helper --> Simple["string / vector / optional"]
    Raw --> Parser["your JSON library"]
```

Helpers:

- are stateless namespace functions;
- accept `const ClientEvent &`;
- never mutate the event;
- parse privately with the library's JSON implementation;
- return owned values, never pointers into an internal DOM;
- return `std::nullopt`, an empty collection, or `false` for a wrong event or
  malformed payload.

Malformed entries are not partially accepted. A malformed standard list or
result causes the complete typed parse to fail.

---

## 2. Helper families

| Header | Main typed result |
| --- | --- |
| `ClientEventHelper.h` | object string, `JsonRpcError`, common result fields |
| `DiscoveryEventHelper.h` | `DiscoveryResult` |
| `ToolsEventHelper.h` | `ListToolsResult`, `ToolDefinition`, `CallToolResult` |
| `ResourcesEventHelper.h` | Resource list/template/read result models |
| `PromptsEventHelper.h` | `ListPromptsResult`, `PromptDefinition`, `GetPromptResult` |
| `CompletionEventHelper.h` | `CompletionResult` |
| `NotificationEventHelper.h` | progress, log, filter, Resource and Task updates |
| `InputRequestEventHelper.h` | serialized MRTR request and params object strings |
| `TasksEventHelper.h` | `Task`, task result/error/input requests |

Include only the helper families your application uses.

---

## 3. Tool lists

For names only:

```cpp
#include "client/helper/ToolsEventHelper.h"

for (const std::string &name :
     CppMcpClient::ToolsEventHelper::names(event)) {
  std::cout << name << '\n';
}
```

For the complete list:

```cpp
const std::optional<CppMcp::ListToolsResult> list =
    CppMcpClient::ToolsEventHelper::listResult(event);

if (list.has_value()) {
  for (const CppMcp::ToolDefinition &tool : list->tools) {
    std::cout << tool.name << '\n';
    std::cout << tool.inputSchema_jsonObj << '\n';
  }
}
```

Find one Tool:

```cpp
const std::optional<CppMcp::ToolDefinition> tool =
    CppMcpClient::ToolsEventHelper::find(event, "add_note");
```

The returned definition owns its strings, icons, annotations, and serialized
schemas. It remains valid after the callback returns.

---

## 4. Tool call results

```cpp
const std::optional<CppMcp::CallToolResult> result =
    CppMcpClient::ToolsEventHelper::callResult(event);

if (result.has_value()) {
  if (result->isError) {
    std::cerr << "The Tool reported a domain error.\n";
  }

  for (const CppMcp::ContentBlock &block : result->content) {
    if (std::holds_alternative<CppMcp::TextContent>(block.value)) {
      std::cout << std::get<CppMcp::TextContent>(block.value).text << '\n';
    }
  }
}
```

`structuredContent_jsonval` is intentionally a string because MCP allows any
JSON value:

```cpp
if (result.has_value() && result->structuredContent_jsonval.has_value()) {
  const std::string &json = *result->structuredContent_jsonval;
  // Parse json with your application's JSON library.
}
```

When an application-specific structured result is known to be an object with a
few simple fields, the shared `JsonHelper` avoids adding a JSON library:

```cpp
#include "common/helper/JsonHelper.h"

if (result.has_value() && result->structuredContent_jsonval.has_value()) {
  const std::optional<bool> ready =
      CppMcp::JsonHelper::booleanMember(
          *result->structuredContent_jsonval, "ready");
}
```

`JsonHelper` is shared by clients and servers. It accepts a serialized JSON
object string and returns owned primitive values, object strings, arbitrary
member JSON, or string arrays. It is appropriate for a few known fields. Use
your application JSON library for arbitrary JSON values, large objects, nested
traversal, or schema interpretation.

For simple output, `ToolsEventHelper::textContent(event)` returns all text
blocks directly.

---

## 5. Discovery

```cpp
#include "client/helper/DiscoveryEventHelper.h"

const std::optional<CppMcp::DiscoveryResult> discovery =
    CppMcpClient::DiscoveryEventHelper::result(event);

if (discovery.has_value() && discovery->capabilities.tools.has_value()) {
  client.listTools();
}
```

Shortcuts remain available:

```cpp
const std::optional<std::string> name =
    CppMcpClient::DiscoveryEventHelper::serverName(event);

if (CppMcpClient::DiscoveryEventHelper::hasExtension(
        event, "io.modelcontextprotocol/tasks")) {
  // The server advertises Tasks.
}
```

The typed result also owns `ttlMs` and `cacheScope`. These are hints for an
application cache; the helper does not create or invalidate a cache for you.
Chapter 14 builds that policy.

---

## 6. Resources and Prompts

Resource definition:

```cpp
const std::optional<CppMcp::ResourceDefinition> resource =
    CppMcpClient::ResourcesEventHelper::findByUri(
        event, "file:///project/config.json");
```

Resource contents:

```cpp
for (const std::string &text :
     CppMcpClient::ResourcesEventHelper::textContents(event)) {
  std::cout << text << '\n';
}
```

Prompt definition and result:

```cpp
const std::optional<CppMcp::PromptDefinition> prompt =
    CppMcpClient::PromptsEventHelper::find(event, "summarize");

const std::optional<CppMcp::GetPromptResult> generated =
    CppMcpClient::PromptsEventHelper::promptResult(event);
```

The full typed Resource list, Resource Template list, read result, Prompt list,
and Prompt result are available through each namespace's `*Result()` method.

---

## 7. Completion

```cpp
#include "client/helper/CompletionEventHelper.h"

const std::optional<CppMcp::CompletionResult> completion =
    CppMcpClient::CompletionEventHelper::result(event);

if (completion.has_value()) {
  for (const std::string &value : completion->values) {
    std::cout << value << '\n';
  }
}
```

The `values()`, `total()`, and `hasMore()` shortcuts use the same strict parser.

---

## 8. Errors and common result fields

```cpp
#include "client/helper/ClientEventHelper.h"

if (CppMcpClient::ClientEventHelper::isFailure(event)) {
  const std::optional<std::string> message =
      CppMcpClient::ClientEventHelper::errorMessage(event);
  const std::optional<std::int64_t> code =
      CppMcpClient::ClientEventHelper::errorCode(event);
}
```

Use `resultJsonObj()`, `nextCursor()`, `ttlMs()`, and `cacheScope()` when you
need a common field without parsing a feature-specific model.

---

## 9. Notifications

Progress:

```cpp
const std::optional<CppMcp::ProgressNotification> progress =
    CppMcpClient::NotificationEventHelper::progressResult(event);
```

Logs:

```cpp
const std::optional<CppMcp::LogMessageNotification> log =
    CppMcpClient::NotificationEventHelper::logResult(event);
```

Subscription acknowledgement:

```cpp
const std::optional<CppMcp::SubscriptionFilter> accepted =
    CppMcpClient::NotificationEventHelper::acceptedFilter(event);
```

Task update:

```cpp
const std::optional<CppMcp::Task> task =
    CppMcpClient::NotificationEventHelper::task(event);
```

Each returned object is owned by the caller.

---

## 10. MRTR input requests

`ClientEvent` stays lean and carries the MRTR payload as serialized JSON. The
helper returns the complete request or its params as owned object strings:

```cpp
const std::optional<std::string> request_jsonObj =
    CppMcpClient::InputRequestEventHelper::requestJsonObj(event);
const std::optional<std::string> params_jsonObj =
    CppMcpClient::InputRequestEventHelper::paramsJsonObj(event);
```

For standard sampling, elicitation, and roots requests, use the typed helpers:

```cpp
#include "common/MRTR.h"

const std::optional<CppMcp::CreateMessageRequest> sampling =
    CppMcpClient::InputRequestEventHelper::sampling(event);
const std::optional<CppMcp::ElicitRequest> elicitation =
    CppMcpClient::InputRequestEventHelper::elicitation(event);
const std::optional<CppMcp::ListRootsRequest> roots =
    CppMcpClient::InputRequestEventHelper::roots(event);
```

These are owned, JSON-library-neutral values. For a custom extension, use
`InputRequestEventHelper::custom(event)`. Its optional `params_jsonObj` remains
an explicit object string, which you may parse with your chosen JSON library.

Never parse or modify `requestState`. `MCPClient` stores and echoes it during
the retry.

---

## 11. Tasks

```cpp
const std::optional<CppMcp::Task> task =
    CppMcpClient::TasksEventHelper::task(event);

if (task.has_value()) {
  std::cout << task->taskId << '\n';
}
```

Outstanding input requests are owned typed MRTR values:

```cpp
const std::map<std::string, CppMcp::InputRequest> inputs =
    CppMcpClient::TasksEventHelper::inputRequests(event);
```

A completed Task result is `std::optional<std::string>` and a failed Task error
is `std::optional<JsonRpcError>`.

---

## 12. Use your own JSON library

The raw payload is always available:

```cpp
nlohmann::json payload =
    nlohmann::json::parse(event.data_jsonval);
```

The library does not require `nlohmann::json`; this simply demonstrates that
the application controls its parser.

Use raw parsing for:

- extension-defined events;
- extension `_meta`;
- application-specific `structuredContent`;
- diagnostics and protocol inspection.

Use typed event helpers for standard MCP fields. Use
`CppMcp::JsonHelper` for a few known fields inside an application-defined
object. Use an application-owned JSON parser for everything more complex. This
keeps simple code small without pretending to provide a general JSON or JSON
Schema API.

---

## Checkpoint

You should now understand:

1. `event.data_jsonval` is the complete raw payload;
2. helpers return owned values, not borrowed DOM pointers;
3. standard payloads are parsed strictly and atomically;
4. open JSON remains an explicitly named `_jsonObj` or `_jsonval` string;
5. `CppMcp::JsonHelper` can decode small object-valued open JSON on either side;
6. canonical MRTR requests are available as neutral typed helper results.

Next: [Chapter 05 — Calling Server Features](05_calling_server_features.md).
