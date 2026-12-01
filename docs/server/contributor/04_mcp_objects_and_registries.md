# MCP Objects, Handlers, Registries, and Runtime Internals

## Beginner orientation — MCP, the spec, and server objects

MCP defines server-visible capability types such as Tools, Resources, Prompts,
and Completion. `libCppMcp` represents those concepts as C++ objects registered
with handlers. The handlers own protocol method behavior (`tools/list`,
`resources/read`, `prompts/get`, etc.), while objects own application-specific
work.

- **Why this document matters:** object and registry changes affect discovery,
  method results, notifications, schema validation, and rate-limit cleanup.
- **What this document covers:** `RpcBase`, Tools, Resources, Providers,
  Templates, Prompts, Completion providers, handlers, registries, snapshots,
  PIMPL, schemas, and object rules.
- **How to use it:** use it before changing public object APIs, list output,
  registration/unregistration behavior, or handler-owned registries.

This tutorial explains the MCP object model inside the server library: Tools,
Resources, Resource Providers, Resource Templates, Prompts, Completion
Providers, handlers, registries, metadata conversion, schema validation, and
rate-limit rule registration.

It is for contributors changing the public object APIs or handler registry
behavior.

---

## Chapter 1 — Object vs handler responsibilities

`libCppMcp` separates domain objects from protocol handlers.

Objects represent user-provided capability implementations:

- `Tool`
- `Resource`
- `ResourceProvider`
- `ResourceTemplate`
- `Prompt`
- `CompletionProvider`

Handlers own protocol methods and registries:

- `ToolsHandler`
- `ResourcesHandler`
- `PromptsHandler`
- `CompletionHandler`

The object should know how to do domain work. The handler should know how to
validate method params, find the object, call it, and convert its metadata/result
to MCP wire JSON.

Embedders never reach the handlers directly. `MCPServer::registerObject` and
`MCPServer::unregisterObject` are the only public entry points; each inspects the
object's runtime type with `dynamic_pointer_cast` and routes it to the matching
internal handler. This is why the handler classes are internal — the routing
layer keeps the public surface to a single register/unregister pair.

```mermaid
flowchart LR
    APP[Embedder object] -->|subclasses| OBJ[Tool / Resource / Prompt / Provider]
    OBJ -->|registerObject| SERVER[MCPServer]
    SERVER -->|dynamic_pointer_cast route| HANDLER[Built-in handler]
    HANDLER -->|handler method| SERVER
    SERVER -->|JSON-RPC dispatch| CLIENT[MCP client]
```

---

## Chapter 2 — Shared `RpcBase`

Most MCP objects inherit from `RpcBase`. It stores common data and helper hooks:

- name;
- description;
- title;
- validated icon descriptors;
- validated application `_meta`;
- optional object-level rate-limit rule;
- non-owning bound `MCPServer` pointer;
- protected `sendProgress(...)` helper;
- protected `sendNotification(...)` helper.

`RpcBase` binds directly to the owning `MCPServer`. The pointer is non-owning,
guarded by the PIMPL, and used only by protected runtime helpers.

When `MCPServer::registerObject` routes an object to a built-in handler, the
registry binds the server pointer. `unregisterObject` releases the binding.
Objects cannot be registered with two servers at once.

```mermaid
flowchart LR
    OBJECT[RpcBase object] -->|non-owning binding| SERVER[MCPServer]
    OBJECT -->|sendProgress / sendNotification| SERVER
    SERVER --> TRANSPORT[Transport]
```

Common metadata is immutable and validated once in the `RpcBase` constructor:

- `icons` uses typed `CppMcp::Icon` values;
- `_meta` uses an optional `std::string meta_jsonObj`;
- malformed JSON, invalid icon URIs, invalid `_meta` keys, and MCP-reserved
  `_meta` prefixes throw `std::invalid_argument`.

The constructor validates neutral typed/serialized metadata once. Surface
handlers build private wire JSON from the public values when needed. Tool
construction validates its neutral schemas. Tool registration uses the shared
private schema service to build one immutable `ToolDefinition` with parsed
schemas, wire annotations, and SEP-2243 header specs; tools/list, tools/call,
Task workers, and HTTP admission share the definition rather than reparsing
serialized schema text per request.

List handlers reuse the stored canonical values instead of sanitizing them on
every request.

---

## Chapter 3 — PIMPL rules for object classes

Public object classes use PIMPL so the public ABI/layout is not tied to MCP
metadata evolution.

Public classes with PIMPL include:

- `Tool`
- `Resource`
- `ResourceTemplate`
- `Prompt`
- `CompletionProvider`
- built-in handlers
- auth/JWT/JWKS helpers

Facade methods should forward to `impl_`. Do not put business logic in the
facade. Add assertions at construction/bind boundaries for guaranteed internal
pointers instead of sprinkling repeated null checks in callers.

When adding a metadata field:

1. Add it to the immutable `Params` type when embedders configure it.
2. Store it in the owning `Impl`.
3. Add a getter only when runtime code needs to read it.
4. Keep public facade methods as forwards.
5. Normalize or validate once at construction/registration when possible.
6. Update handler JSON conversion.
7. Add tests for list/discover output.
8. Update user docs.

Do not add construction-only setters. Private handlers do not use PIMPL; their
registries, task state, and subscription state are direct private members
because they have no public ABI.

---

## Chapter 4 — Tool internals

`Tool` exposes model-invocable actions through:

- `tools/list`
- `tools/call`

Tool metadata includes:

- `name` and `description` from `RpcBase`;
- `title`;
- `inputSchema`;
- `outputSchema`;
- `icons`;
- `annotations`;
- `execution` metadata such as task support;
- `_meta`.

`Tool` parses and validates its neutral serialized schemas once during
construction. `ToolsHandler` then owns registry uniqueness, converts tools into
list entries, validates `tools/call` params and arguments against the cached
schema, passes serialized arguments to the Tool, strictly converts typed
`CallToolResult`/`InputRequiredResult` values, tracks synchronous in-flight
calls for cancellation, and starts tasks when the tool/client combination
allows task execution.

Use JSON-RPC errors for malformed tool calls. Use `CallToolResult.isError` for
domain failures after the tool is successfully invoked.

---

## Chapter 5 — Resource internals

Resources expose readable context through:

- `resources/list`
- `resources/read`
- `resources/templates/list`
- `notifications/resources/list_changed`
- `notifications/resources/updated`

Resource metadata includes:

- `uri`;
- `name` and `description`;
- `mimeType`;
- `title`;
- `icons`;
- `annotations`;
- `_meta`;
- optional `size`.

`ResourcesHandler` owns three registries:

- static resources;
- dynamic `ResourceProvider`s;
- `ResourceTemplate`s.

For `resources/read`, the handler checks static resources first and then asks
providers. Providers receive the current principal key so they can expose
caller-specific resource sets.

---

## Chapter 6 — ResourceProvider internals

`ResourceProvider` is for dynamic resources not known at startup. It has two
methods:

```cpp
listResources(principal_key)
getResource(principal_key, uri)
```

Contributors should preserve these rules:

- providers require immutable `ResourceProvider::Params` construction metadata,
  just like every other `RpcBase` subclass;
- providers can be called concurrently;
- providers must not assume protocol sessions;
- provider failures should not corrupt the registry;
- listing should snapshot provider pointers before invoking them;
- the principal key is an isolation hint derived from authenticated server state.

If provider behavior changes, update both the test fixture server and the bash
shell example because both use dynamic resources.

---

## Chapter 7 — ResourceTemplate internals

Resource Templates expose URI patterns, not readable data by themselves.

Metadata includes:

- `uriTemplate`;
- `name` and `description`;
- `mimeType`;
- `title`;
- `icons`;
- `annotations`;
- `_meta`.

There is no server-side expansion callback. Resource Templates are immutable
discovery metadata; clients expand the RFC 6570 template and then send the
concrete URI to `resources/read`. Dynamic lookup belongs in `ResourceProvider`,
not in `ResourceTemplate`.

Registration requires a non-empty schema-required name and syntactically valid
RFC 6570 `uriTemplate`. Completion providers of `ref/resource` kind use the
same validator, and malformed resource-template references are rejected before
registry lookup. When changing templates, keep `resources/templates/list`
stable and update completion provider matching when URI-template keys change.

---

## Chapter 8 — Prompt internals

Prompts expose reusable message templates through:

- `prompts/list`
- `prompts/get`

Prompt metadata includes:

- `name` and `description`;
- argument list;
- `title`;
- `icons`;
- `_meta`.

`PromptsHandler` validates required prompt arguments before calling
`Prompt::get(ctx)`. Prompt results can be normal prompt messages or MRTR
`input_required` results.

Adding prompt argument features requires updates in:

- `Prompt` public API;
- `Prompt.cpp` storage;
- `PromptsHandler` list JSON;
- prompt argument validation;
- completion providers when suggestions depend on new argument metadata.

---

## Chapter 9 — CompletionProvider internals

Completion providers implement `completion/complete` for either:

- `ref/prompt` by prompt name;
- `ref/resource` by resource-template URI.

`CompletionHandler` validates the `ref`, `argument`, and `context` shapes,
locates the provider by reference key, invokes `complete(...)`, caps values at
100, and returns:

```json
{
  "completion": {
    "values": [],
    "total": 0,
    "hasMore": false
  }
}
```

Completion providers have no MCP list-changed notification. Registry changes do
not broadcast.

---

## Chapter 10 — Registry mutation patterns

Registry mutation must be safe and observable. All mutation enters through
`MCPServer::registerObject` / `MCPServer::unregisterObject`, which
`dynamic_pointer_cast` the object to each known type and forward to the matching
handler. Unregistration is **by pointer only** — the embedder keeps the
`shared_ptr` it registered and passes the same pointer back; there is no
remove-by-name/URI API.

Registration pattern:

1. Route the object to a handler by runtime type; reject null/unrecognized.
2. Validate required names, URIs/URI templates, schemas, and type-specific
   invariants.
3. Lock registry.
4. Insert or append object.
5. Bind object to handler if it derives from `RpcBase`.
6. Register object-level rate-limit rule if present.
7. Unlock.
8. Broadcast list-changed notification for surfaces that support it.

Unregistration pattern:

1. Route the object to a handler by runtime type.
2. Lock registry.
3. Find object by pointer identity.
4. Remove it.
5. Unbind handler.
6. Remove object-level rate-limit rule.
7. Unlock.
8. Broadcast list-changed if something was removed.

Avoid calling user code while holding registry locks.

```mermaid
flowchart TD
    MUTATE[registerObject/unregisterObject] --> ROUTE[dynamic_pointer_cast to handler]
    ROUTE --> VALIDATE[Validate pointer/schema]
    VALIDATE --> LOCK[Lock registry]
    LOCK --> UPDATE[Insert/remove object]
    UPDATE --> BIND[Bind/unbind handler]
    BIND --> RATE[Add/remove object rate-limit rule]
    RATE --> UNLOCK[Unlock registry]
    UNLOCK --> NOTIFY[Broadcast list_changed when applicable]
```

---

## Chapter 11 — Snapshot iteration

Handlers should snapshot registries before list/read/call iteration:

```cpp
std::vector<std::shared_ptr<Tool>> tools = snapshotTools();
for (const auto &tool : tools) {
  // no registry mutex held here
}
```

This avoids deadlocks and iterator invalidation if user code registers or
unregisters objects during a request.

---

## Chapter 12 — JSON Schema validation for objects

`JsonSchemaValidator` validates JSON Schema 2020-12. Tool input/output schemas
are parsed and compiled at Tool construction; arguments are validated before
execution.

Contributor rules:

- invalid schemas should be rejected early;
- invalid call arguments should return `Invalid params`;
- schema error messages should be testable and understandable;
- new dialect/keyword support needs tests for valid and invalid cases.

Do not silently accept malformed schemas; it makes later call behavior
unpredictable.

---

## Chapter 13 — Object-level rate-limit rules

Objects that inherit `RpcBase` can carry a `RateLimitRule`. Handlers register the
rule with the server-owned `RateLimiter` using the method and object key.

Examples:

- Tool: method `tools/call`, key `params.name`.
- Resource: method `resources/read`, key `params.uri`.
- Prompt: method `prompts/get`, key `params.name`.
- Completion provider: method `completion/complete`, key from completion ref.

When object keys change, update both rate-limit extraction and pointer-based
unregister cleanup.

---

## Chapter 14 — List-changed notifications

Registry changes broadcast standard notifications:

- tools: `notifications/tools/list_changed`;
- resources/templates/providers: `notifications/resources/list_changed`;
- prompts: `notifications/prompts/list_changed`.

Completion providers do not have a standard list-changed notification.

Callers should pass explicit capability keys to broadcast helpers. Do not infer
subscription routing from method-name strings.

---

## Chapter 15 — Tests for object changes

When changing object/registry behavior, add tests for:

- discovery capability advertisement;
- list output shape;
- invalid registration if exposed through fixture tools;
- invalid method params;
- successful call/read/get/complete;
- unregister behavior;
- list-changed notification routing;
- object-level rate-limit cleanup;
- HTTP routing header `Mcp-Name` for object-addressed methods.
