# Server Helper Architecture

This chapter explains the optional public server helpers for contributors who
modify `libCppMcp`.

The user-facing guide is
[Optional Server Helpers](../user/13_server_helpers.md).

---

## 1. Architectural role

```mermaid
flowchart LR
    App["Tool / Prompt / Resource / MethodHandler"]
    CommonJson["include/common/helper<br/>shared JSON accessors"]
    Helpers["include/server/helper<br/>server convenience API"]
    Core["MCP typed public models"]
    Private["private/common JSON adapters"]
    Wire["server handlers and wire protocol"]

    App --> CommonJson
    App --> Helpers
    App --> Core
    CommonJson --> Private
    Helpers --> Core
    Helpers --> Private
    Core --> Wire
```

Helpers sit beside public extension points. They do not:

- own server lifecycle;
- dispatch requests;
- register callbacks;
- bypass Tool schema validation;
- expose the internal jsoncons DOM;
- replace typed MCP models.

---

## 2. Public helper families

| Header | Responsibility |
| --- | --- |
| `ToolHelper.h` | Build common object-root Tool JSON Schemas. |
| `InputContextHelper.h` | Decode typed MRTR retry responses by input key. |
| `PromptHelper.h` | Build one-text-message Prompt results. |
| `ResourceHelper.h` | Build one-content text or blob Resource results. |
| `CompletionHelper.h` | Select prefix completion candidates and metadata. |

Each helper has one matching `.cpp` under `libCppMcp/src/server/helper`.

`CppMcp::JsonHelper` is intentionally not a server helper. It lives under
`libCppMcp/include/common/helper` with its implementation under
`libCppMcp/src/common/helper`, because client and server applications both
receive application-defined serialized JSON objects.

---

## 3. Boundary rules

Public helper headers:

- declare functions and small parameter structs only;
- use `CppMcpServer`;
- expose only STL and public `CppMcp` types;
- include no private headers;
- mention no jsoncons type;
- return owned values.

Implementations may use `private/common/MCPJson.h` and
`private/common/MCPTypesJson.h`.

The shared `JsonHelper` follows the same public-header rules but uses namespace
`CppMcp`. It reparses per accessor by design. This keeps each API stateless and
prevents DOM lifetime exposure. Do not add a public parsed-object handle.
Applications with many lookups should use their own parser.

---

## 4. Why schema construction belongs here

Tool input schemas are construction-time public configuration, but the complete
JSON Schema language is too large for a C++ builder API.

`ToolHelper::objectSchemaJsonObj` deliberately supports only common object schemas:

- primitive property type;
- description;
- required membership;
- string enum;
- numeric bounds;
- string length bounds;
- additional-properties policy.

Do not grow this into a full JSON Schema AST. Advanced schemas remain explicit
serialized object text from the application's chosen JSON library.

Validation is split:

1. `ToolHelper` rejects inconsistent builder parameters.
2. `Tool` construction performs the existing JSON Schema 2020-12 validation.
3. Registration builds one immutable private `ToolDefinition` containing the
   parsed schemas, annotations, and routing-header specs.

The public `Tool` retains only its neutral immutable schema values. Do not add a
process-global side table keyed by `Tool *`; registered wire/runtime state
belongs to `ToolDefinition`.

---

## 5. Avoid duplicate wrappers

Before adding a helper, check whether the core type already has a clear factory.

Examples:

- `CallToolResult::makeText()` already exists, so no
  `ToolHelper::textResult()` was added.
- `ResourceContents::makeText()` exists, but building a complete
  `ReadResourceResult` also requires cache fields; `ResourceHelper::textResult`
  removes real repetition.
- MRTR request builders already live in `common/MRTR.h`; the server helper only
  adds response lookup from `InputContext`.

This rule prevents helper-on-helper nesting.

---

## 6. Testing requirements

Helper changes require:

1. transport-free unit coverage in the server fixture, plus client fixture
   coverage when a common helper changes;
2. source-hygiene checks for JSON-neutral public declarations;
3. usage in the Notes example when the API is user-facing;
4. clean installed-package consumer compilation;
5. production-adapter round trips and authoritative schema validation;
6. regenerated user and contributor Doxygen.

Malformed and type-mismatched inputs must produce deterministic empty values or
documented exceptions.

---

## 7. Adding another helper

Add a helper only if all of these are true:

1. server applications repeat the operation, or both sides repeat it when the
   proposed API genuinely belongs under `common/helper`;
2. it removes meaningful parsing or result-assembly noise;
3. it returns a public owned type;
4. it has one clear responsibility;
5. it does not alias an existing method;
6. it can remain declaration-only in the public header;
7. it has focused tests and a real example.

If the proposed helper needs a public DOM handle, mutable view, global registry,
or callback layer, it is probably the wrong abstraction.
