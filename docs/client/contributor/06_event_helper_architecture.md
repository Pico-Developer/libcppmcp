# Client Event Helper Architecture

The public helper namespaces under `include/client/helper` convert the neutral
`ClientEvent::data_jsonval` payload into owned standard-library protocol
models.

They are the typed read boundary for standard MCP client responses and
notifications. Raw extension data remains available through
`event.data_jsonval`.

---

## 1. Data flow

```mermaid
flowchart LR
    Wire["validated inbound JSON"] --> Event["ClientEvent::data_jsonval<br/>std::string"]
    Event --> Extract["private EventExtraction"]
    Extract --> Convert["private MCPTypesJson"]
    Convert --> Public["owned public model"]
    Event --> AppParser["application parser<br/>for extensions"]
```

The client serializes an inbound event payload once when constructing the
event. A helper parses that serialized value when called and returns an owned
model. It never exposes the internal DOM or stores a reference to the event.

---

## 2. Public layout

Declarations:

```text
libCppMcp/include/client/helper/
```

Implementations:

```text
libCppMcp/src/client/helper/
```

Private shared parsing:

```text
libCppMcp/private/client/helper/EventExtraction.h
libCppMcp/private/common/MCPTypesJson.h
```

Each semantic family has one namespace and matching source file. Do not add
wrapper classes, inheritance, compatibility aliases, or inline
implementations.

---

## 3. Return strategy

Return simple values for narrow questions:

- `bool`;
- `std::optional<std::string>`;
- `std::optional<std::int64_t>`;
- `std::optional<double>`;
- `std::vector<std::string>`.

Return owned typed models for complete standard values:

- `DiscoveryResult`;
- list result models and individual definitions;
- `CallToolResult`, `GetPromptResult`, `ReadResourceResult`;
- `CompletionResult`;
- `ProgressNotification`, `LogMessageNotification`;
- `SubscriptionFilter`;
- `Task`;
- `JsonRpcError`.

Open or extension-defined JSON remains an owned serialized strings.

Never return:

- `jsoncons::json`;
- a pointer or reference into a parsed DOM;
- a mutable view into `ClientEvent`;
- a compatibility wrapper around an old return type.

---

## 4. Strict failure behavior

For the wrong event type, wrong method, or malformed payload, return:

- `false`;
- `std::nullopt`;
- an empty collection.

Standard structured parsing is atomic. If one Tool, Resource, Prompt,
completion value, content block, or Task field is malformed, the complete
typed result fails. Do not skip malformed entries and return a partial standard
result.

This rule prevents applications from silently acting on server data that did
not satisfy the MCP schema.

Allocation failures are not protocol-shape failures and may propagate.

---

## 5. Event-boundary validation

`RequestTracker` calls the private `CppMcp::isValidClientResult()` before a
built-in convenience request emits success.

It validates:

- discovery;
- Tool, Resource, Resource Template, and Prompt lists;
- Tool and Prompt results;
- Resource reads;
- completion results;
- Task creation and `tasks/get`;
- Task update/cancel acknowledgements;
- graceful subscription completion.

A malformed built-in result produces `RequestFailed`. Helpers repeat semantic
parsing because they return typed owned values, but they must never be the only
place malformed standard data is detected.

`MCPClient::Impl::handleNotification()` applies the same principle to known
notifications. Malformed progress, logging, Resource update, Task update,
subscription acknowledgement, cancellation, or list-change params produce a
`TransportError` and are not delivered as their typed event. Unknown extension
notifications remain open and become `GenericNotification`.

Generic extension methods remain open: the library validates JSON-RPC and the
common `resultType` contract but leaves extension result semantics to the
application.

---

## 6. `EventExtraction`

`EventExtraction` owns low-level event parsing:

- parse `event.data_jsonval` into a private DOM;
- locate a response result;
- match event type and method;
- read simple members used by generic helpers.

It is private implementation plumbing. Public code should use semantic helper
names, not generic member lookup.

Avoid parsing the same event twice in one helper operation. In particular,
`successfulMethod()` checks event metadata only; the caller then invokes
`responseResult()` once.

---

## 7. `MCPTypesJson`

The private conversion layer is the shared source of truth for protocol model
validation. A public helper should call the same converter used by server or
client boundaries rather than implement a second parser.

Examples:

- `listToolsResultFromJson`;
- `callToolResultFromJson`;
- `discoveryResultFromJson`;
- `taskFromJson`;
- `progressNotificationFromJson`.

Converters preserve valid extension and `_meta` JSON in neutral wrappers while
strictly validating standard required fields.

---

## 8. MRTR boundary

Phase 5 intentionally removed `ClientEvent::inputRequest`. The event contains
only:

- `key`;
- complete serialized `request`;
- optional serialized object `params`;
- opaque `requestState`.

`InputRequestEventHelper` includes the neutral `common/MRTR.h` model and
returns owned `InputRequest`, `CreateMessageRequest`, `ElicitRequest`,
`ListRootsRequest`, or `CustomInputRequest` values. Raw `request()` and
`params()` accessors remain available for extensions and diagnostics.

Canonical MRTR also remains private tracker state so `provideInput()` can
validate the response variant against the original request. Public helpers and
private tracking share the same strict `MCPTypesJson` adapters rather than
maintaining separate parsers.

---

## 9. Adding a helper

Checklist:

1. Confirm a common application need.
2. Identify exact event type and method.
3. Reuse or add a neutral public model.
4. Reuse a private `MCPTypesJson` converter.
5. Define empty behavior for wrong event/malformed data.
6. Add full Doxygen emphasizing owned return values.
7. Add valid, malformed, and wrong-event synthetic tests.
8. Add a real integration assertion where practical.
9. Update the client user helper chapter.

Do not add speculative one-field helpers when the complete typed result already
makes the field easy to read.

---

## 10. Testing rules

Synthetic helper tests must cover:

- valid complete models;
- malformed required members;
- malformed entries inside standard arrays;
- wrong method or event type;
- no partial values from malformed standard payloads;
- owned results that remain usable independently of the event.

Core tracker tests must separately prove malformed built-in results become
`RequestFailed`.

Integration tests cover real discovery, lists, Tool structured content,
notifications, subscriptions, MRTR, and Tasks over stdio and HTTP.

---

## 11. Performance rules

- Parse once per complete helper operation.
- Do not parse once per returned field inside a loop.
- Reserve output collection capacity.
- Reuse private converters rather than round-tripping through public wrappers.
- Return owned typed values; correctness and safe lifetime take priority over
  exposing a borrowed DOM.
- Do not compile JSON Schemas in helpers.
- Do not cache event payloads globally.

Applications that need many fields from one event should call the complete
`result()`/`listResult()`/`task()` helper once and read the returned model,
rather than call several scalar helpers that each parse independently.

---

## 12. Review questions

Before merging a helper change, verify:

1. Is the header free of JSON-library types?
2. Is the result owned?
3. Does malformed standard data fail atomically?
4. Is the same converter used elsewhere?
5. Does the tracker reject malformed built-in success results?
6. Are extension fields preserved?
7. Are comments, user docs, and tests updated?
8. Did the change avoid compatibility overloads?

---

Continue to [Extension and API Boundaries](07_extension_and_api_boundaries.md).
