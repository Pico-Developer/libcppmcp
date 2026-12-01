# Chapter 06 — Notifications, Subscriptions, and Progress

So far every exchange has been "client asks, server answers." This chapter adds
messages the server sends **on its own**: a progress bar during slow work, and a
signal that "the list of resources changed." These are **notifications** —
one-way messages with no reply (Chapter 01, section 3).

---

## 1. Two kinds of server-sent messages

```mermaid
flowchart TD
    subgraph "Request-scoped"
        P["Progress<br/>notifications/progress"]
        note1["Tied to ONE in-flight request.<br/>Travels back on that request's stream.<br/>Example: export_notes progress"]
    end
    subgraph "Broadcast to subscribers"
        L["List changed / resource updated<br/>notifications/*/list_changed"]
        note2["Sent to clients that asked to listen.<br/>Example: 'a note was added'"]
    end
```

- **Progress** is scoped to a single request. While a slow tool runs, it emits
  progress updates that flow back on that request's own channel.
- **Broadcast notifications** go to any client that opened a subscription. These
  announce server-wide changes like "the tool list changed" or "a resource was
  updated."

Task-augmented work is the exception: it does not emit progress or logging
notifications after returning its task handle. Clients watch Task state with
`tasks/get` or a `notifications/tasks` subscription.

MCP logging (`notifications/message`) remains available in 2026-07-28 but is
deprecated by SEP-2577. This tutorial uses progress and subscriptions for new
work. Prefer `stderr` for stdio process logs and OpenTelemetry for production
observability.

---

## 2. Progress: a live bar for slow work

A client that wants progress includes a **progress token** in the request's
`_meta`. If it does, your tool may emit progress values that strictly increase
toward a total.

```mermaid
sequenceDiagram
    participant Client
    participant Tool as export_notes
    Client->>Tool: tools/call export_notes (_meta has progressToken)
    Tool-->>Client: progress 1/3
    Tool-->>Client: progress 2/3
    Tool-->>Client: progress 3/3
    Tool-->>Client: final result
```

Our `export_notes` tool
([`NoteAdvancedTools.cpp`](../../../examples/notes/server/src/NoteAdvancedTools.cpp))
reports progress as it walks the notes:

```cpp
std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
ExportNotesTool::execute(const CppMcp::InputContext &ctx,
                         const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  const std::vector<Note> notes = store_->list();

  std::string out;
  const double total = static_cast<double>(notes.size());
  double done = 0.0;
  for (const Note &note : notes) {
    out += note.title + ": " + note.body + "\n";
    done += 1.0;
    // Ordinary calls may carry a progressToken. Task workers do not; their
    // status is exposed through the Task APIs, so this is a no-op for them.
    sendProgress(ctx, done, total, "Exporting notes");
  }

  return CppMcp::CallToolResult::makeText(
      out.empty() ? "(no notes)" : out);
}
```

`sendProgress` is a helper available inside any Tool, Resource, or
Prompt. Its arguments are:

- `ctx.streamKey` — the current request's internal response-stream key;
- `ctx.progressToken` — the optional typed token supplied by the client;
- `done`, `total` — the numbers for the bar;
- a human-readable message.

The best part: if the client did **not** send a progress token,
`sendProgress` quietly does nothing. So you can always call it without
first checking — no `if` needed.

> **Rule the server enforces:** progress must strictly increase. If you send
> `2` then `1`, the smaller value is dropped. This prevents a progress bar from
> jumping backward.

---

## 3. Subscriptions: opting in to broadcasts

Some clients want to hear about changes without polling. They send
`subscriptions/listen` to open a long-lived stream and say which notification
types they care about.

The request has a required `params.notifications` object:

```json
{
  "jsonrpc": "2.0",
  "id": "listen-1",
  "method": "subscriptions/listen",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": {
        "name": "notes-client",
        "version": "1.0"
      },
      "io.modelcontextprotocol/clientCapabilities": {}
    },
    "notifications": {
      "resourcesListChanged": true,
      "resourceSubscriptions": ["note://note-1"]
    }
  }
}
```

The first message is an acknowledgement. It carries the subscription id and
the subset the server accepted:

```json
{
  "jsonrpc": "2.0",
  "method": "notifications/subscriptions/acknowledged",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/subscriptionId": "listen-1"
    },
    "notifications": {
      "resourcesListChanged": true,
      "resourceSubscriptions": ["note://note-1"]
    }
  }
}
```

Malformed or missing `notifications` is rejected. Task filters use
`notifications.taskIds` and also require the client to declare the
`io.modelcontextprotocol/tasks` extension.

```mermaid
sequenceDiagram
    participant Client
    participant Server
    Client->>Server: subscriptions/listen notifications={...}
    Server-->>Client: notifications/subscriptions/acknowledged
    Note over Server: stream stays open
    Client->>Server: tools/call add_note
    Server-->>Client: (on the listen stream) resources/list_changed
    Note over Client: refreshes its resource list
```

You do not implement the subscription machinery — the library does. Your job is
to *broadcast* at the right moments.

---

## 4. Announcing changes

When your registry changes — a tool, resource, or prompt is added or removed —
the library **automatically** broadcasts the matching `list_changed`
notification. For example, unregistering a tool sends
`notifications/tools/list_changed` to subscribers with no code from you.

For data changes within a resource, you announce it yourself with
`notifyResourceUpdated`. If our notes server wanted to tell subscribers that a
specific note changed, it would call:

```cpp
server.notifyResourceUpdated("note://note-1");
```

This sends `notifications/resources/updated` for that URI to every subscriber
watching it. A natural place to call it is right after a tool modifies a note.

```mermaid
flowchart LR
    Edit["A note's body changes"] --> Notify["server.notifyResourceUpdated<br/>(note://note-1)"]
    Notify --> Sub["Subscribers watching<br/>note://note-1 are told"]
```

---

## 5. Cancellation: the client changes its mind

A client can abandon an in-flight request by sending
`notifications/cancelled` with the request id. A long-running tool can react by
overriding `cancel()` and stopping its work early. Cancellation is cooperative:
the library routes the signal to your tool, and your tool decides how to wind
down. For most short tools you can ignore it; for long loops, check a
cancellation flag between iterations.

---

## 6. Custom notifications

If you build a custom extension method, you can send your own notification
types with `server.sendNotification(streamKey, ...)`.
The stream key must identify an open request or subscription; a principal name
is not a stream key. Stick to the
standard ones (`progress`, `list_changed`, `updated`) unless you have a specific
need, because clients understand those out of the box.

Chapter 14 adds a complete `MethodHandler` extension example.

---

## 7. Where we are

Your server can now report progress on slow work and announce changes to
listeners. Next comes the most advanced interaction pattern: in
[Chapter 07 — Multi Round-Trip Requests (MRTR)](07_mrtr.md) the server asks the
*client* to do something (like run the model) and continue the original request.
