# Chapter 06 — Notifications and Subscriptions

Ordinary requests end with one terminal event. Notifications are different:
they are server-sent updates that can arrive while another request is running or
while a long-lived subscription is open.

This chapter covers:

- progress;
- log messages;
- list-changed notifications;
- resource updates;
- `subscriptions/listen`;
- unknown extension notifications.

---

## 1. Request result versus notification

```mermaid
sequenceDiagram
    participant App
    participant Client as MCPClient
    participant Server

    App->>Client: callTool("slow_export")
    Client->>Server: tools/call
    Server-->>Client: notifications/progress 1/3
    Client-->>App: Progress event
    Server-->>Client: notifications/progress 2/3
    Client-->>App: Progress event
    Server-->>Client: tools/call result
    Client-->>App: RequestCompleted event
```

The progress events do not finish the request. The later terminal event does.

---

## 2. Ask for progress

Progress is opt-in. Add a `progressToken` to the request's `_meta`:

```cpp
CppMcpClient::RequestHandle export_request =
    client.call(
        "tools/call",
        R"({"name":"slow_export","arguments":{},"_meta":{"progressToken":"export-17"}})");
```

The client preserves your `_meta.progressToken` while injecting the required
protocol metadata.

Handle progress:

```cpp
if (event.type == CppMcpClient::ClientEventType::Progress) {
  const std::optional<CppMcp::ProgressNotification> progress =
      CppMcpClient::NotificationEventHelper::progressResult(event);
  if (progress.has_value()) {
    std::cout << progress->progress << " / "
              << progress->total.value_or(0.0) << " "
              << progress->message.value_or(std::string()) << '\n';
  }
}
```

When the token matches an active request, `event.requestHandle` and
`event.userData` are correlated to that request.

The server is not required to send progress even when requested.

---

## 3. Receive log messages

MCP 2026-07-28 uses a per-request log-level opt-in. Put the desired level in
request `_meta`:

> **Deprecated feature:** MCP logging remains supported in this revision, but
> SEP-2577 schedules it for eventual removal. New applications should prefer
> process logging (`stderr` for stdio) and OpenTelemetry. Use this section only
> when interoperating with servers that still implement MCP log notifications.

```cpp
CppMcpClient::RequestHandle handle =
    client.call(
        "com.example/work",
        R"({"_meta":{"io.modelcontextprotocol/logLevel":"info"}})");
```

Log notifications arrive as `LogMessage`:

```cpp
if (event.type == CppMcpClient::ClientEventType::LogMessage) {
  const std::optional<CppMcp::LogMessageNotification> log =
      CppMcpClient::NotificationEventHelper::logResult(event);
  if (log.has_value()) {
    std::cout << "[" << CppMcp::toString(log->level) << "] "
              << log->logger.value_or(std::string()) << ": "
              << log->data_jsonval << '\n';
  }
}
```

If you omit the log level, the server must not send request-scoped log
notifications for that request.

---

## 4. Why subscriptions exist

A Tool or Resource registry can change after discovery. Repeated polling wastes
work. A subscription keeps one request open so the server can send selected
updates.

```mermaid
sequenceDiagram
    participant App
    participant Client
    participant Server

    App->>Client: listen(filter)
    Client->>Server: subscriptions/listen
    Server-->>Client: subscriptions/acknowledged
    Client-->>App: SubscriptionStarted
    Server-->>Client: notifications/tools/list_changed
    Client-->>App: ToolsListChanged
    Server-->>Client: notifications/resources/updated
    Client-->>App: ResourceUpdated
```

---

## 5. Open a subscription

Build the contents of `params.notifications`:

```cpp
CppMcp::SubscriptionFilter filter;
filter.toolsListChanged = true;
filter.promptsListChanged = true;
filter.resourcesListChanged = true;
filter.resourceSubscriptions.push_back("file:///project/config.json");

CppMcpClient::RequestHandle subscription =
    client.listen(filter, user_data, 60.0);
```

`listen()` adds the outer `notifications` wrapper and request metadata.
The last argument is the time allowed to establish the stream and receive this
acknowledgement. It is **not** an inactivity timeout after acknowledgement.

The first event should be `SubscriptionStarted`:

```cpp
if (event.type ==
    CppMcpClient::ClientEventType::SubscriptionStarted) {
  const std::optional<CppMcp::SubscriptionFilter> accepted =
      CppMcpClient::NotificationEventHelper::acceptedFilter(event);
}
```

Its data includes:

- the accepted `notifications` filter;
- `_meta.io.modelcontextprotocol/subscriptionId`.

The server may accept only a subset of your filter. Use the acknowledgement as
the source of truth.

After `SubscriptionStarted`, a quiet stream remains active until you cancel it,
the server sends a graceful final response, the transport fails, or you call
`stop()`. MCP servers are not required to send keepalive comments, so silence
alone does not expire a subscription.

---

## 6. Handle list changes

```cpp
switch (event.type) {
  case CppMcpClient::ClientEventType::ToolsListChanged:
    client.listTools();
    break;

  case CppMcpClient::ClientEventType::PromptsListChanged:
    client.listPrompts();
    break;

  case CppMcpClient::ClientEventType::ResourcesListChanged:
    client.listResources();
    client.listResourceTemplates();
    break;

  default:
    break;
}
```

This code issues fresh non-blocking requests from the callback. That is allowed.

Do not assume the notification contains the new list. A list-changed
notification tells you to refresh.

---

## 7. Handle a Resource update

```cpp
if (event.type == CppMcpClient::ClientEventType::ResourceUpdated) {
  const std::optional<std::string> uri =
      CppMcpClient::NotificationEventHelper::resourceUri(event);
  if (uri.has_value()) {
    client.readResource(*uri);
  }
}
```

Only URIs included in the accepted `resourceSubscriptions` filter should be
expected on that subscription stream.

---

## 8. Task update notifications

When the tasks extension is enabled, task changes arrive as `TaskUpdated`.

```cpp
if (event.type == CppMcpClient::ClientEventType::TaskUpdated) {
  const std::optional<CppMcp::Task> task =
      CppMcpClient::NotificationEventHelper::task(event);
}
```

Chapter 08 explains the full task workflow.

---

## 9. Unknown notifications

A structurally valid notification with an unrecognized method becomes
`GenericNotification`:

```cpp
if (event.type ==
    CppMcpClient::ClientEventType::GenericNotification) {
  std::cout << "Extension notification " << event.method
            << ": " << event.data_jsonval << '\n';
}
```

`GenericNotification` is fire-and-forget. It has no input handle and requires no
response.

Do not confuse it with `CustomRequest`, which is an MRTR input request that
pauses a logical operation and must be answered. Chapter 07 explains that
difference.

---

## 10. Cancel a subscription

A subscription is represented by its original request handle:

```cpp
client.cancel(subscription);
```

The terminal event is `RequestCancelled`. The handle receives exactly one
terminal event.

For HTTP, cancellation closes the active response stream. For stdio, the client
sends the appropriate cancellation notification when the transport cannot
cancel directly.

`stop()` also cancels every open subscription.

---

## 11. Keep subscription callbacks lightweight

List changes can arrive quickly. Avoid expensive work while holding your own
global lock.

Better pattern:

```mermaid
flowchart LR
    Callback["MCP callback"] --> Queue["Application work queue"]
    Queue --> Worker["UI / application worker"]
    Worker --> State["Application state"]
```

The MCP callback can issue a refresh request or enqueue an application command,
then return.

---

## Checkpoint

You should now understand:

1. progress does not complete a request;
2. logs require per-request opt-in;
3. subscriptions have an acknowledgement and an accepted filter;
4. list changes tell you to refresh;
5. `GenericNotification` requires no response;
6. cancellation closes a subscription.

Next: [Chapter 07 — Multi Round-Trip Requests](07_mrtr_and_custom_requests.md).
