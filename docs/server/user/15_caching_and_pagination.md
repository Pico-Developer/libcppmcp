# Chapter 15 — Caching and Pagination

MCP list responses can become large, and repeatedly fetching unchanged data
wastes time. MCP 2026-07-28 therefore defines:

- opaque cursor pagination for list methods;
- `ttlMs` and `cacheScope` hints for cacheable complete results;
- list-change and Resource-update notifications for immediate invalidation.

`libCppMcp` implements the wire mechanics automatically. Server applications
need to understand which choices are automatic and which belong in a Resource
result.

---

## 1. Cacheable server results

The following complete results carry cache hints:

| Method | Who supplies the hints in this library? |
| --- | --- |
| `server/discover` | The built-in discovery handler. |
| `tools/list` | The built-in Tools handler. |
| `prompts/list` | The built-in Prompts handler. |
| `resources/list` | The built-in Resources handler. |
| `resources/templates/list` | The built-in Resources handler. |
| `resources/read` | Your typed `ReadResourceResult`. |

An MRTR `input_required` result is not cacheable. A completed retry request
that carries `inputResponses` or `requestState` also must not be cached. The
`input_required` result carries no cache hints. A completed `resources/read`
retry still has the schema-required `ttlMs` and `cacheScope` fields because it
is a `ReadResourceResult`, but a compliant client must ignore those hints for
that retry and must not cache it.

Every complete cacheable result contains:

```json
{
  "resultType": "complete",
  "ttlMs": 0,
  "cacheScope": "public"
}
```

The actual result also contains the operation-specific fields.

---

## 2. What `ttlMs` means

`ttlMs` is the number of milliseconds for which a client may consider the
response fresh.

- `0` means immediately stale;
- a positive value lets a client reuse the response until its local freshness
  time expires;
- it is a hint, not a guarantee that the data cannot change earlier.

The current built-in handlers use `ttlMs: 0` for discovery and every list
surface. This is conservative: clients may retain the response, but they should
consider it stale whenever they next need authoritative data.

There is currently no `ServerCreateInfo` setting for a custom discovery or
list TTL. Do not imply that registering a Tool, Prompt, Resource, or Template
sets a longer list TTL. If future API work adds configurable list caching, it
must preserve notification invalidation and principal-dependent visibility.

Resource reads are different: your callback owns the typed result and may
choose its TTL.

---

## 3. Choose Resource-read cache hints

The helper makes the choice explicit:

```cpp
#include "server/helper/ResourceHelper.h"

return CppMcpServer::ResourceHelper::textResult(
    getUri(),
    document_text,
    std::string("text/plain"),
    CppMcp::CacheScope::Private,
    30'000);
```

This result may be considered fresh for 30 seconds and reused only in the same
authorization context.

Choose a TTL based on how the data changes:

| Resource behavior | Starting policy |
| --- | --- |
| User-specific live data | `Private`, short TTL or zero |
| Immutable public documentation | `Public`, longer positive TTL |
| Data changed by server Tools | Positive TTL only when you also emit Resource updates, otherwise short or zero |
| Highly sensitive or rapidly changing data | `Private`, zero |

`ResourceHelper::textResult()` and `blobResult()` default to `Private` and
`ttlMs == 0`, which is the safest starting point.

You can also build `CppMcp::ReadResourceResult` directly:

```cpp
CppMcp::ReadResourceResult result;
result.contents.push_back(CppMcp::ResourceContents::makeText(
    getUri(), document_text, std::string("text/plain")));
result.cacheScope = CppMcp::CacheScope::Private;
result.ttlMs = 5'000;
return result;
```

The wire adapter validates the complete typed result before returning it.

---

## 4. `Public` versus `Private`

`cacheScope` is a visibility statement:

| Scope | Meaning |
| --- | --- |
| `Public` | The response is not user-specific and may be shared across authorization contexts. |
| `Private` | The response may be reused only in the same authorization context. |

Do not mark a response `Public` merely because its URI is public-looking. If
authentication, tenant membership, permissions, locale, feature flags, or
principal-specific filtering can change the content, use `Private`.

The built-in list handlers choose scope conservatively:

- unauthenticated Tools, Prompts, and Resource Templates lists are `public`;
- authenticated Tools, Prompts, and Resource Templates lists are `private`;
- `resources/list` is `private` when authenticated or when any
  `ResourceProvider` may produce principal-specific entries;
- an unauthenticated static Resource list is `public`;
- discovery is currently `public`.

`cacheScope` does not replace authorization. Every incoming request still
passes through authentication and authorization before its handler runs.

---

## 5. Automatic list pagination

The built-in server paginates:

- `tools/list`;
- `prompts/list`;
- `resources/list`;
- `resources/templates/list`.

Your `Tool`, `Prompt`, `Resource`, `ResourceProvider`, and `ResourceTemplate`
classes do not parse cursors. The handler takes a snapshot, selects the page,
and emits `nextCursor` when more entries remain.

```mermaid
sequenceDiagram
    participant Client
    participant Handler as Built-in list handler
    participant Registry

    Client->>Handler: tools/list (no cursor)
    Handler->>Registry: snapshot
    Handler-->>Client: first page + nextCursor
    Client->>Handler: tools/list (cursor)
    Handler->>Registry: snapshot
    Handler-->>Client: next page
```

The default page size is 50. The implementation also accepts a non-standard
integer `limit` for testing and controlled clients, clamped to at most 1000.
Portable MCP clients must not depend on `limit`; the MCP specification assigns
page-size choice to the server.

---

## 6. Cursors are private implementation data

Clients must treat a cursor as opaque. Server application code should do the
same:

- do not expose or document the current cursor encoding;
- do not parse a cursor in a Tool or Resource callback;
- do not create a cursor from a registry index;
- do not promise that a cursor survives a server upgrade or registry change.

The current built-in encoding is an internal implementation detail. Only these
wire rules are part of the contract:

- a request without `cursor` asks for the first page;
- a response with `nextCursor` says another page may exist;
- an absent `nextCursor` means the traversal is finished;
- malformed or invalid cursors return JSON-RPC `-32602`;
- an empty string is still a cursor value under the protocol, not an
  end-of-list marker.

---

## 7. Snapshot consistency

The registry snapshot is safe for one handler invocation, but MCP does not
guarantee one consistent snapshot across multiple page requests.

If an object is added or removed between pages, a client may observe a gap or
duplicate. A server should therefore:

- keep registry order deterministic;
- avoid unnecessary registration churn;
- send the relevant list-changed notification;
- let a client that needs consistency restart from the first page.

The built-in handlers already use snapshot iteration so concurrent
registration does not invalidate a live C++ iterator.

---

## 8. Automatic list invalidation

Registration and unregistration automatically broadcast:

| Registry mutation | Notification |
| --- | --- |
| Tool | `notifications/tools/list_changed` |
| Prompt | `notifications/prompts/list_changed` |
| Resource, ResourceProvider, or ResourceTemplate | `notifications/resources/list_changed` |

The notification is delivered only to matching `subscriptions/listen`
streams. It tells a client to treat its cached page chain as stale and fetch
again when needed.

You do not manually send a list-changed notification after
`registerObject()` or `unregisterObject()`:

```cpp
std::shared_ptr<MyTool> tool = std::make_shared<MyTool>();
server.registerObject(tool);    // broadcasts tools/list_changed
server.unregisterObject(tool);  // broadcasts tools/list_changed
```

Check the returned `bool`; a failed registry mutation does not represent a
change and must not be presented as one.

---

## 9. Resource content invalidation

A list change means the set or metadata of Resources changed. It does not say
that the contents of one existing URI changed.

For Resource content, emit:

```cpp
server.notifyResourceUpdated("note://note-1");
```

or, from a registered Resource:

```cpp
notifyUpdated();
```

This produces `notifications/resources/updated` for subscribers watching the
URI. A client should invalidate cached `resources/read` results for that URI.

```mermaid
flowchart LR
    Tool["Tool edits note-1"] --> Store["Persist new content"]
    Store --> Notify["notifyResourceUpdated(note://note-1)"]
    Notify --> Client["Client invalidates cached read"]
    Client --> Read["resources/read when needed"]
```

Emit after the underlying state change succeeds. The notification is not the
data itself and is not a durable queue; clients may still re-fetch after TTL
expiry when they did not receive a notification.

---

## 10. ResourceProvider responsibilities

A `ResourceProvider` can return principal-dependent lists and dynamically
resolve reads. The built-in handler therefore marks any provider-backed
`resources/list` result `Private`, even on an unauthenticated request.

Provider code remains responsible for:

- filtering entries by the supplied principal;
- returning deterministic order when possible;
- returning stable Resource URIs;
- choosing safe `ReadResourceResult` cache hints for dynamically resolved
  Resources;
- arranging a Resource-update notification when provider-owned content
  changes;
- broadcasting a Resources list-change signal when the provider's available
  set changes without a register/unregister call.

The public API automatically broadcasts list changes when a provider object is
registered or unregistered. It cannot know when the provider's internal data
set changes. If your dynamic provider changes its listing at runtime, have the
server owner call:

```cpp
server.broadcastNotification(
    CppMcp::kCapabilityResources,
    CppMcp::toString(
        CppMcp::MethodNames::NotificationsResourcesListChanged));
```

Do this only after a successful change. The built-in list TTL remains zero, so
clients that missed the notification still re-fetch on demand.

---

## 11. Security checklist

Before returning a positive TTL or `Public` scope:

1. Does content vary by authenticated principal or granted scopes?
2. Could a shared gateway serve this response to another user?
3. Does a Tool mutate this Resource before the TTL expires?
4. Will the mutation path emit `resources/updated` after success?
5. Does the URI itself reveal private information?
6. Are authorization checks still applied to every fresh request?

When uncertain, choose `Private` and `ttlMs == 0`. You can safely relax the
policy after measuring behavior; accidentally sharing private cached data is
much harder to repair.

---

## 12. Testing checklist

Test both protocol fields and application intent:

1. all cacheable complete results contain nonnegative `ttlMs`;
2. `cacheScope` is exactly `public` or `private`;
3. authenticated and provider-backed lists are `private`;
4. static unauthenticated lists have the expected public scope;
5. a list larger than 50 returns a `nextCursor`;
6. following cursors returns every expected entry;
7. malformed cursors return `-32602`;
8. registration and unregistration emit matching list-change notifications;
9. Resource mutation emits `resources/updated` for the correct URI;
10. an MRTR `input_required` result has no cache hints;
11. a private Resource result is never reused across test principals.

The repository's schema and surface suites exercise the built-in fields and
pagination behavior. Add application tests for your Resource TTL/scope and
mutation-notification policy.

---

## Checkpoint

You should now understand:

1. which cache hints the built-in handlers add;
2. why built-in list and discovery TTLs are currently zero;
3. how to choose Resource-read TTL and scope;
4. which list methods paginate automatically;
5. why cursor encoding stays private;
6. when list-change notifications are automatic;
7. when Resource-update notifications are your responsibility.

Return to the [Server Guide index](00_start_here.md). For the matching client
cache policy, read
[Client Chapter 14 — Caching and Pagination](../../client/user/14_caching_and_pagination.md).
