# Client Extension and API Boundaries

This chapter explains where new client functionality should enter the design
without exposing private machinery, duplicating state, or weakening the PIMPL
contract.

---

## 1. Public surface goals

The client public API should expose:

- immutable construction configuration;
- event types and payload;
- logical handles;
- lifecycle;
- generic request/notification;
- ergonomic standard method helpers;
- inline MRTR input response;
- Task request helpers;
- custom transport contract.

It should not expose:

- worker pools;
- request maps;
- JSON-RPC id allocation;
- transport session objects;
- timeout thread;
- run generation;
- internal state enums;
- HTTP/stderr details;
- mutable callback setters;
- internal handler registries.

---

## 2. PIMPL mirror rule

Every public `MCPClient` method forwards to same-signature Impl method.

Impl may have additional private helpers.

Facade must contain:

- no conditionals;
- no transformations;
- no null checks;
- no state mutation.

When adding public method:

1. declare and Doxygen document in header;
2. declare exact Impl method;
3. implement business logic in Impl;
4. add one-line facade forwarder;
5. add tests/docs.

No backward-compatible overload unless explicitly required. This project allows
breaking cleanup.

---

## 3. Adding a convenience request

Use generic internal `call`.

Example pattern:

```cpp
RequestHandle MCPClient::Impl::listExample(void *user_data,
                                           double timeout_seconds) {
  return callParsed("example/list", jsoncons::json::object(), user_data,
                    timeout_seconds);
}
```

This code is inside `MCPClient::Impl`; `jsoncons` is allowed only at that
private implementation boundary. A new public request must still accept typed
values or a clearly named serialized string such as `params_jsonObj`.

Checklist:

- canonical method source when standard;
- params object shape;
- no duplicated metadata injection;
- no dedicated response path;
- return zero behavior while stopped;
- Doxygen param/return;
- user guide placement;
- fixture method support;
- terminal event assertion.

---

## 4. Generic extension request

Applications can already use:

```cpp
client.call("com.example/method", params, user_data, timeout);
```

Do not add convenience API for every extension.

Add framework convenience only when:

- extension is first-party/standard enough;
- method shape is stable;
- helper materially reduces mistakes;
- capability negotiation is documented;
- tests cover it.

Otherwise generic call is correct boundary.

---

## 5. Adding an event type

Before adding enum, ask whether existing generic event is sufficient.

Known notification:

- add specialized event if application value is broad and stable;
- map exact method in classifier;
- preserve GenericNotification fallback.

Known MRTR input:

- add specialized event before CustomRequest fallback;
- validate request shape;
- document result shape;
- add provideInput round trip.

Lifecycle/terminal:

- review one-terminal invariant and stop drain;
- update all switch statements and fixture summary.

Every enum value requires Doxygen.

---

## 6. `ClientEvent::data_jsonval` is public schema

Even though data is JSON, shape is API.

Current:

- terminal: complete response or local error;
- notification: params;
- MRTR: key, request, optional requestState;
- lifecycle: null unless error payload.

If changing:

- update Doxygen;
- update user docs;
- update fixture assertions;
- avoid silently removing fields;
- avoid unnecessary deep copies;
- keep original wire objects where useful.

---

## 7. Event callback immutability

Callback is construction-only.

Do not reintroduce `registerEventCallback` or setter.

Reasons:

- callback replacement races active dispatch;
- requires synchronization/copy semantics;
- complicates restart and ownership;
- mutable observer APIs tend to grow registration layers;
- construction style matches server/client create-info pattern.

If application needs fanout, it can implement fanout in its callback.

---

## 8. Avoid handler overarchitecture

Previous client design had:

- ClientHandler hierarchy;
- built-in handlers;
- handler registry;
- response router;
- server state cache;
- worker queue.

Current event callback replaces those public/internal layers.

Do not recreate:

- one class per notification;
- ListChanged base layer;
- callback registry inside client;
- cache hook subclass API;
- blocking response router.

Use:

- classifier functions;
- small named tasks;
- one callback;
- application-owned caches.

---

## 9. Adding custom transport behavior

Public `Transport` is the only custom transport extension point.

Do not expose concrete Poco/Stdio classes publicly merely for configuration.

If custom transport needs configuration, application subclass owns it.

Base additions should be transport-generic and necessary for MCPClient
coordination.

Any new virtual method is ABI/API expansion. Document:

- call concurrency;
- lifecycle;
- return meaning;
- failure behavior;
- ownership;
- callback delivery constraints.

---

## 10. Built-in transport privacy

Private declarations:

```text
libCppMcp/private/client/Transport/
```

Implementations:

```text
libCppMcp/src/client/Transport/
```

Users select via `CppMcp::TransportKind`.

Keep POCO types, process fds, sessions, schema cache private.

---

## 11. Shared versus client-specific helpers

Use `common` only when concept is genuinely shared.

Shared examples:

- method names;
- `CppMcp::JsonHelper` under `common/helper` for small serialized-object
  lookups used by either side;
- MRTR typed result helpers;
- HTTP header encoding;
- ThreadPool internal primitive.

Client-specific examples:

- RequestMetadata;
- ClientEvent classification;
- request correlation;
- client transports.

Do not move something to common merely because server might use it someday.
`JsonHelper` is common because both client and server APIs deliberately expose
open JSON as serialized strings, and both application types need the same
primitive lookup behavior.

---

## 12. Capability handling

Client capabilities are immutable JSON in create info and injected per request.
The constructor validates their canonical object shapes and prefixed extension
identifiers before any transport starts.

The client does not maintain negotiated capability state.

Do not:

- infer from previous requests;
- mutate capabilities after construction;
- omit required empty object;
- automatically advertise capability just because code contains handler.

Applications declare what they can fulfill.

Framework may provide typed helpers later, but source remains create info.

---

## 13. CustomRequest boundary

CustomRequest is for structurally valid extension-defined MRTR request.

Framework checks generic shape, not extension semantics.

Application checks:

- extension declared;
- method recognized;
- params schema;
- security/user consent;
- result shape.

Do not convert every unknown message into CustomRequest:

- direct server JSON-RPC request remains unsupported TransportError;
- unknown notification is GenericNotification;
- malformed MRTR fails logical request.

---

## 14. UserData boundary

`void *userData` is intentionally opaque.

Framework:

- stores pointer;
- copies to correlated events;
- never dereferences/frees.

Do not add ownership aliases or shared_ptr overloads just for compatibility.

Application can build typed wrapper.

If adding typed correlation in future, design direct API rather than overload
explosion.

---

## 15. Handle semantics

Zero = rejected/no active handle.

Nonzero:

- lifetime-unique;
- opaque;
- not wire id;
- stable across MRTR;
- stale after terminal event;
- cannot target new run.

Do not expose JSON-RPC id or allow caller-specified id unless architecture is
explicitly reconsidered. Internal ids must change per MRTR retry.

---

## 16. API naming/style

- classes/structs in CppMcpClient;
- member variables trailing underscore in implementation;
- no `using` aliases as compatibility bridge;
- no legacy method aliases;
- no long inline lambdas;
- prefer named task/callable types for asynchronous work;
- header declarations only;
- matching filenames;
- Doxygen every public symbol/member.

---

## 17. Documentation obligations

Public API change:

- update Doxygen;
- update client user guide relevant chapter;
- update complete example if used;
- update README index when chapter/new major surface;
- update client contributor docs;
- compile the server and client examples.

Internal behavior change:

- update contributor chapter;
- update tests;
- user docs only if observable contract changes.

---

## 18. Review questions

Before approving extension:

1. Can generic `call` or GenericNotification/CustomRequest already handle it?
2. Does it belong in app rather than framework?
3. Is state per run or lifetime?
4. Does it preserve one terminal event?
5. Does stop still quiesce it?
6. Is transport responsibility generic?
7. Is callback invoked outside locks?
8. Are stale handles/messages harmless?
9. Are public docs complete?
10. Is backward compatibility code being added unnecessarily?

---

Continue to [Build and Debugging Workflow](08_build_debugging_workflow.md).
