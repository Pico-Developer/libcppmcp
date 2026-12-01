# Chapter 05 — Calling Server Features

You can now connect and correlate events. This chapter uses the main
server-owned MCP features:

- Tools;
- Resources and Resource Templates;
- Prompts;
- Completion.

Every convenience method is asynchronous and follows the same pattern:

1. construct params;
2. call the method;
3. store the returned handle if needed;
4. read the eventual terminal event.

Convenience methods reject locally malformed request shapes by returning handle
zero. They do not silently replace arrays/scalars with empty objects. Check the
returned handle before storing correlation state.

---

## 1. Start with discovery

Discovery is not a session handshake, but it is a useful first request because
it tells you what the server currently offers.

```cpp
CppMcpClient::RequestHandle discovery = client.discover();
```

Use the discovery helper:

```cpp
const std::optional<CppMcp::DiscoveryResult> result =
    CppMcpClient::DiscoveryEventHelper::result(event);

if (result.has_value() && result->capabilities.tools.has_value()) {
  client.listTools();
}
```

Only call optional surfaces your application understands. A server may expose
Tools but no Prompts, or Resources but no Completion providers.

```mermaid
flowchart TD
    Discover["server/discover result"] --> Tools{"capabilities.tools?"}
    Discover --> Resources{"capabilities.resources?"}
    Discover --> Prompts{"capabilities.prompts?"}
    Discover --> Completion{"capabilities.completions_jsonObj?"}
```

The server can change registries later and send list-changed notifications, so
discovery is a snapshot, not permanent truth.

---

## 2. List Tools

```cpp
CppMcpClient::RequestHandle handle = client.listTools();
```

The successful result contains a `tools` array:

```json
{
  "result": {
    "resultType": "complete",
    "tools": [
      {
        "name": "add_note",
        "description": "Add a note",
        "inputSchema": {
          "type": "object"
        }
      }
    ],
    "ttlMs": 0,
    "cacheScope": "public"
  }
}
```

Use the typed helper:

```cpp
const std::optional<CppMcp::ListToolsResult> result =
    CppMcpClient::ToolsEventHelper::listResult(event);

if (result.has_value()) {
  for (const CppMcp::ToolDefinition &tool : result->tools) {
    std::cout << tool.name << '\n';
  }
}
```

The client validates the complete standard result before emitting
`RequestCompleted`. A malformed Tool entry fails the request rather than
producing a partial list.

`listTools()` also lets the HTTP transport learn which tool arguments should be
mirrored into `Mcp-Param-*` routing headers.

---

## 3. Call a Tool

```cpp
CppMcpClient::RequestHandle handle =
    client.callTool(
        "add_note",
        R"({"title":"Groceries","body":"Milk and bread"})");
```

`arguments_jsonObj` is a normal string containing one complete serialized JSON
object. Create that text with literals, a serializer you own, or any JSON
library.

The server validates `arguments` against the Tool's `inputSchema`.

A normal result can contain:

- `content`: MCP content blocks;
- `structuredContent`: any JSON value matching the Tool's `outputSchema`;
- `isError`: true when the Tool ran but reported a domain failure.

```cpp
const std::optional<CppMcp::CallToolResult> result =
    CppMcpClient::ToolsEventHelper::callResult(event);

if (result.has_value() && result->isError) {
  std::cerr << "The tool ran but reported an error.\n";
}
if (result.has_value() && result->structuredContent_jsonval.has_value()) {
  std::cout << *result->structuredContent_jsonval << '\n';
}
```

### Tool error versus request failure

These are different:

| Situation | Event | Payload |
| --- | --- | --- |
| Tool ran and reports a domain problem | `RequestCompleted` | `result.isError == true` |
| Unknown Tool, invalid protocol params, transport failure | `RequestFailed` | JSON-RPC or local error |

Do not treat every `isError` Tool result as a failed JSON-RPC exchange.

---

## 4. List Resources

```cpp
CppMcpClient::RequestHandle resources = client.listResources();
```

A Resource has a URI:

```json
{
  "name": "Project configuration",
  "uri": "file:///project/config.json",
  "mimeType": "application/json"
}
```

The result array is `result.resources`.

---

## 5. Read a Resource

```cpp
CppMcpClient::RequestHandle read =
    client.readResource("file:///project/config.json");
```

The result contains `contents`, usually text or blob resource contents:

```json
{
  "result": {
    "resultType": "complete",
    "contents": [
      {
        "uri": "file:///project/config.json",
        "mimeType": "application/json",
        "text": "{\"enabled\":true}"
      }
    ],
    "ttlMs": 0,
    "cacheScope": "private"
  }
}
```

One read may return several content entries.

---

## 6. List Resource Templates

Templates advertise URI patterns such as:

```text
note://{id}
```

```cpp
CppMcpClient::RequestHandle templates =
    client.listResourceTemplates();
```

Read `result.resourceTemplates`. A template is not itself Resource content; it
helps your application construct a URI for a later `readResource()` call.

---

## 7. List and get Prompts

List available Prompt templates:

```cpp
CppMcpClient::RequestHandle prompts = client.listPrompts();
```

Then provide string-valued argument values:

```cpp
CppMcpClient::RequestHandle prompt =
    client.getPrompt("summarize_notes", {{"style", "brief"}});
```

A successful `prompts/get` result contains `messages`:

```json
{
  "result": {
    "resultType": "complete",
    "messages": [
      {
        "role": "user",
        "content": {
          "type": "text",
          "text": "Summarize these notes..."
        }
      }
    ]
  }
}
```

The client decides whether and how to send those messages to an AI model.

---

## 8. Request Completion

Completion suggests values while a user fills in a Prompt or Resource Template
argument.

Prompt reference:

```cpp
CppMcp::CompletionReference reference;
reference.kind = CppMcp::CompletionRefKind::Prompt;
reference.value = "summarize_notes";

CppMcpClient::RequestHandle completion =
    client.complete(reference, "style", "br", {{"topic", "project"}});
```

Resource-template reference:

```cpp
CppMcp::CompletionReference reference;
reference.kind = CppMcp::CompletionRefKind::Resource;
reference.value = "note://{id}";
```

The result contains:

```json
{
  "result": {
    "resultType": "complete",
    "completion": {
      "values": ["brief"],
      "total": 1,
      "hasMore": false
    }
  }
}
```

The server returns suggestions; the user or application still chooses the final
value.

---

## 9. Pagination

List results may contain `nextCursor`. The current convenience list methods do
not take a cursor, so use the generic `call()` method for subsequent pages:

```cpp
std::string params_jsonObj =
    std::string("{\"cursor\":\"") + escapeJson(next_cursor) + "\"}";

CppMcpClient::RequestHandle next =
    client.call("tools/list", params_jsonObj);
```

Treat the cursor as opaque. Do not parse or modify it. An absent cursor means
the list is finished. An empty string is still a cursor value under the MCP
specification; only absence means "no next page."
`escapeJson` above represents your application's serializer; do not concatenate
unescaped external text in production.

The page size belongs to the server. Do not assume that every page contains the
same number of entries, and do not send an application-defined page number in
place of the cursor.

Continue until `nextCursor` is absent:

```mermaid
flowchart LR
    First["tools/list"] --> Has1{"nextCursor?"}
    Has1 -->|yes| Next["tools/list(cursor)"]
    Next --> Has2{"nextCursor?"}
    Has2 -->|yes| Next
    Has1 -->|no| Done
    Has2 -->|no| Done
```

---

## 10. Generic extension methods

The convenience methods cover the implemented core surfaces. Use `call()` for
an extension:

```cpp
CppMcpClient::RequestHandle handle =
    client.call("com.example/status",
                R"({"query":"status"})");
```

The library still injects request `_meta`, applies the timeout, correlates the
response, and emits a terminal event.

Use `notify()` for a documented fire-and-forget extension notification:

```cpp
client.notify("com.example/client_ready");
```

---

## 11. A simple method-based dispatcher

```cpp
void handleCompleted(const CppMcpClient::ClientEvent &event) {
  if (event.method == "tools/list") {
    // Update the Tool menu.
  } else if (event.method == "resources/read") {
    // Display Resource contents.
  } else if (event.method == "prompts/get") {
    // Forward Prompt messages to the model.
  }
}
```

For larger applications, combine method matching with your own operation table
from Chapter 03.

---

## Checkpoint

You now know how to:

1. inspect discovery before using optional surfaces;
2. list and call Tools;
3. list/read Resources and Templates;
4. list/get Prompts;
5. request argument Completion;
6. use `call()` for pagination and extensions.

Next: [Chapter 06 — Notifications and Subscriptions](06_notifications_and_subscriptions.md).

For production cache keys, TTL freshness, notification invalidation, and
invalid-cursor recovery, continue later with
[Chapter 14 — Caching and Pagination](14_caching_and_pagination.md).
