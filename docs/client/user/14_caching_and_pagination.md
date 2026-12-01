# Chapter 14 — Caching and Pagination

The client can fetch Tools, Resources, Resource Templates, and Prompts without
writing a cache. A production application often needs more:

- avoid repeating a list request while its result is still fresh;
- respond immediately when the server says a list or Resource changed;
- collect large lists one page at a time;
- keep private data separated by authorization context.

`MCPClient` validates and delivers the protocol data, but it intentionally does
not own an application cache. This chapter shows the policy your application
must add around the asynchronous API.

---

## 1. Which results are cacheable?

MCP 2026-07-28 requires cache hints on complete results from:

| Method | Typical cache key |
| --- | --- |
| `server/discover` | method plus result-affecting request params |
| `tools/list` | method plus cursor |
| `prompts/list` | method plus cursor |
| `resources/list` | method plus cursor |
| `resources/templates/list` | method plus cursor |
| `resources/read` | method plus Resource URI |

The method and every parameter that can change the result belong in the key.
Do not serve a cached `resources/read` result for another URI, or a cached page
for another cursor.

An `input_required` MRTR result is not complete and must not be cached.
Likewise, a completed retry request that carried `inputResponses` or
`requestState` must not be cached because those inputs are not represented by
the ordinary method-and-params cache key.

```mermaid
flowchart TD
    Event["successful terminal event"] --> Type{"resultType?"}
    Type -->|"input_required"| No["do not cache"]
    Type -->|"complete"| Method{"cacheable method?"}
    Method -->|no| No
    Method -->|yes| Retry{"request used MRTR retry state?"}
    Retry -->|yes| No
    Retry -->|no| Store["store with TTL and scope"]
```

---

## 2. Read cache hints

Typed list, discovery, and Resource-read helpers expose cache fields directly:

```cpp
const std::optional<CppMcp::ListToolsResult> tools =
    CppMcpClient::ToolsEventHelper::listResult(event);

if (tools.has_value()) {
  const std::uint64_t ttl_ms = tools->ttlMs;
  const CppMcp::CacheScope scope = tools->cacheScope;
}
```

The common event helper is useful for generic code:

```cpp
#include "client/helper/ClientEventHelper.h"

const std::optional<std::int64_t> ttl_ms =
    CppMcpClient::ClientEventHelper::ttlMs(event);
const std::optional<std::string> scope =
    CppMcpClient::ClientEventHelper::cacheScope(event);
```

The generic helper returns `"public"` or `"private"` for a valid scope. A
malformed cache field makes the standard response fail before it reaches a
successful terminal event; the optional remains useful for methods that are
not cacheable.

---

## 3. Interpret `ttlMs` correctly

Record a monotonic local receive time with each cache entry:

```text
fresh_until = received_at + ttlMs
```

The entry is fresh while:

```text
now < fresh_until
```

Important rules:

- `ttlMs == 0` means immediately stale, not “cache forever”;
- a positive TTL is a freshness hint, not a guarantee that data cannot change;
- check freshness when the application needs the data;
- do not turn the TTL into a fixed background polling interval;
- if you intentionally poll, add jitter and backoff.

Use a monotonic clock such as `std::chrono::steady_clock`, not the wall clock,
so a system-time adjustment does not make an entry unexpectedly fresh or
stale.

```cpp
#include <chrono>

struct CacheTiming {
  std::chrono::steady_clock::time_point receivedAt;
  std::chrono::milliseconds ttl;
};

bool isFresh(const CacheTiming &timing) {
  return std::chrono::steady_clock::now() <
         timing.receivedAt + timing.ttl;
}
```

This example is application code. The library does not start a cache timer.

---

## 4. Honor `cacheScope`

`cacheScope` controls reuse across authorization contexts:

| Scope | Safe reuse |
| --- | --- |
| `Public` | May be shared between callers when your application accepts the server's assertion that the data is not user-specific. |
| `Private` | Reuse only within the same authorization context. Never share it across different access tokens or principals. |

A private cache key therefore needs an application-owned authorization-context
identifier in addition to the MCP method and params:

```text
private key = authorization context + method + result-affecting params
```

Do not use a raw access token as a loggable key. Derive a stable, non-secret
identifier in the layer that owns authentication. The built-in HTTP transport
does not own OAuth tokens or custom authorization headers, so a custom
transport or gateway must also define this cache boundary.

`cacheScope` is not authorization. The server must still authorize every
request, and the client must not use cached metadata to grant access the caller
does not have.

---

## 5. Invalidate on notifications

TTL and subscriptions work together. A relevant notification makes an entry
stale immediately even when its TTL has not expired.

| Event type | Entries to invalidate |
| --- | --- |
| `ToolsListChanged` | All cached pages of `tools/list` for that server and matching authorization context. |
| `PromptsListChanged` | All cached pages of `prompts/list`. |
| `ResourcesListChanged` | All cached pages of `resources/list` and `resources/templates/list`. |
| `ResourceUpdated` | Cached `resources/read` entries for the URI from `NotificationEventHelper::resourceUri(event)`. |

A list-changed notification does not name one page. Invalidate the complete
page chain, including the first page and every cursor page.

```cpp
#include "client/helper/NotificationEventHelper.h"

void handleInvalidation(const CppMcpClient::ClientEvent &event,
                        ApplicationCache &cache) {
  switch (event.type) {
    case CppMcpClient::ClientEventType::ToolsListChanged:
      cache.invalidateMethod("tools/list");
      return;
    case CppMcpClient::ClientEventType::PromptsListChanged:
      cache.invalidateMethod("prompts/list");
      return;
    case CppMcpClient::ClientEventType::ResourcesListChanged:
      cache.invalidateMethod("resources/list");
      cache.invalidateMethod("resources/templates/list");
      return;
    case CppMcpClient::ClientEventType::ResourceUpdated: {
      const std::optional<std::string> uri =
          CppMcpClient::NotificationEventHelper::resourceUri(event);
      if (uri.has_value()) {
        cache.invalidateResource(*uri);
      }
      return;
    }
    default:
      return;
  }
}
```

`ApplicationCache` above represents your thread-safe cache. It is not a
`libCppMcp` class.

You receive these notifications only after opening a matching subscription as
explained in Chapter 06. A server may provide TTL hints without supporting
list-change notifications, so the cache must still handle normal expiry.

---

## 6. Pagination is cursor-based

The following list methods support pagination:

- `tools/list`;
- `prompts/list`;
- `resources/list`;
- `resources/templates/list`.

The server chooses the page size. The client must not assume a fixed size.
Each result may contain `nextCursor`.

```cpp
const std::optional<std::string> cursor =
    CppMcpClient::ClientEventHelper::nextCursor(event);
```

Three rules prevent most pagination bugs:

1. treat the cursor as an opaque string;
2. continue when the optional contains a value, even if that string is empty;
3. stop only when `nextCursor` is absent.

Do not decode, normalize, compare, increment, or generate a cursor.

---

## 7. Request the next page

The no-argument convenience methods request the first page:

```cpp
client.listTools();
```

Use generic `call()` for a cursor page. The pointer remains the same
application-owned correlation value described in Chapter 03:

```cpp
std::string makeCursorParamsJsonObj(const std::string &cursor) {
  // Use your application's JSON serializer so cursor text is escaped.
  return serializeObjectWithStringMember("cursor", cursor);
}

void requestNextToolsPage(CppMcpClient::MCPClient &client,
                          const std::string &next_cursor,
                          void *operation) {
  client.call("tools/list",
              makeCursorParamsJsonObj(next_cursor),
              operation);
}
```

`operation` points to your application state, and
`serializeObjectWithStringMember` represents your application JSON serializer;
the serializer is not a `libCppMcp` symbol. Do not concatenate an untrusted
cursor into JSON without escaping. `MCPClient` injects `_meta` into the supplied
object before sending it.

An asynchronous page collector usually stores:

- the list method;
- accumulated typed entries;
- the cursor used for the in-flight page;
- an application operation object passed through `userData`.

```mermaid
stateDiagram-v2
    [*] --> FirstPage: listTools()
    FirstPage --> Append: RequestCompleted
    Append --> NextPage: nextCursor present
    NextPage --> Append: call("tools/list", cursor)
    Append --> Complete: nextCursor absent
    FirstPage --> Failed: terminal error
    NextPage --> Failed: terminal error
```

Do not block the event callback while waiting for the next page. Submit the
next asynchronous call, update application state under a short lock, and
return.

---

## 8. Cache pages independently

Each page is a separate response with:

- its own cache key, including the cursor that requested it;
- its own receive time;
- its own `ttlMs`;
- the same `cacheScope` as every other page in that list traversal.

Different pages may have different TTL values. There is also no cross-page
snapshot guarantee: if the server changes between requests, the client may see
duplicates or gaps.

Choose policy based on the application's need:

| Need | Policy |
| --- | --- |
| Fast best-effort browsing | Reuse each fresh page independently. |
| One internally consistent full list | Restart from the first page and collect a new traversal. |
| A stale middle page | Re-fetch that page with the cursor that originally requested it. |
| A list-changed notification | Invalidate every page and restart from the first page when next needed. |

---

## 9. Recover from an invalid cursor

A server should return JSON-RPC `-32602` (`Invalid params`) for an invalid or
expired cursor. When a previously valid cursor fails:

1. discard every cached page in that traversal;
2. clear accumulated partial results if consistency matters;
3. request the first page again without a cursor;
4. apply normal retry/backoff policy so a broken server cannot create a tight
   loop.

Do not guess a replacement cursor from the rejected value.

```mermaid
flowchart LR
    Page["request cached cursor"] --> Error{"-32602 invalid cursor?"}
    Error -->|yes| Drop["drop complete page chain"]
    Drop --> Restart["request first page"]
    Error -->|no| Policy["normal error policy"]
```

---

## 10. Thread-safety and stop/restart

Event callbacks may run concurrently. Cache lookup, insertion, invalidation,
and page-collector state must therefore be synchronized by the application.
Keep callback lock sections short.

`stop()` clears client requests and transport work, not application-owned
cache data. Decide explicitly whether a later fresh `start()` should:

- retain public data for the same configured server;
- retain private data only if the authorization context is unchanged;
- discard all entries for the simplest and safest behavior.

Never let a prior-run in-flight response update a new page traversal. The
library prevents old callbacks after `stop()` returns, and your operation state
should also use a run or generation identifier when it outlives one request.

---

## Checkpoint

You should now be able to:

1. identify cacheable complete results;
2. build a key from method and result-affecting params;
3. calculate freshness from local receipt time and `ttlMs`;
4. isolate `Private` entries by authorization context;
5. invalidate list and Resource caches on matching notifications;
6. follow opaque cursors until `nextCursor` is absent;
7. recover from invalid cursors by restarting the traversal.

Return to the [Client Guide index](00_start_here.md), or continue with the
[Client Internals Guide](../contributor/00_start_here_for_contributors.md) when
you want to modify `MCPClient` itself.
