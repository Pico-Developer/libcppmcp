# Chapter 13 — Optional Server Helpers

By this point you can write every server callback with the core typed API. This
chapter introduces optional helpers for the repetitive parts that remain:

- building common Tool input schemas;
- reading simple values from serialized Tool arguments or custom-method params;
- decoding MRTR responses from `InputContext`;
- building one-message Prompt and one-content Resource results;
- filtering Completion candidates by prefix.

Server-specific helpers live under:

```text
libCppMcp/include/server/helper/
```

The JSON field accessor is shared with clients and lives under:

```text
libCppMcp/include/common/helper/JsonHelper.h
```

They are conveniences, not a second server architecture. Your Tool still
inherits `Tool`, your Prompt still inherits `Prompt`, and results still use the
same MCP types.

---

## 1. Choose the smallest useful layer

```mermaid
flowchart TD
    Need["What does the callback need?"]
    Need --> Standard["Standard typed MCP result"]
    Need --> CommonJson["A few common JSON fields"]
    Need --> ComplexJson["Large or deeply nested JSON"]
    Need --> Schema["Common object Tool schema"]
    Need --> AdvancedSchema["Advanced JSON Schema keywords"]

    Standard --> ResultHelpers["PromptHelper / ResourceHelper / CompletionHelper"]
    CommonJson --> JsonHelper["JsonHelper"]
    ComplexJson --> OwnParser["Application-owned JSON library"]
    Schema --> ToolHelper["ToolHelper"]
    AdvancedSchema --> Serialized["Provide serialized object JSON directly"]
```

Use a helper only when it makes the code shorter and clearer. The public API
never requires these headers.

---

## 2. Build a common Tool input schema

Without a helper, a Tool schema is still just one serialized object string.
`ToolHelper` builds the frequent object-schema case:

```cpp
#include "server/helper/ToolHelper.h"

CppMcpServer::Tool::Params AddNoteTool::makeParams() {
  CppMcpServer::Tool::Params params;
  params.name = "add_note";
  params.description = "Create a note.";

  CppMcpServer::ToolHelper::Property title;
  title.name = "title";
  title.description = "Note title.";
  title.required = true;
  title.minLength = 1;

  CppMcpServer::ToolHelper::Property body;
  body.name = "body";
  body.description = "Optional note body.";

  params.inputSchema_jsonObj =
      CppMcpServer::ToolHelper::objectSchemaJsonObj({title, body});
  return params;
}
```

`PropertyType` supports common primitive shapes:

| Type | JSON Schema output |
| --- | --- |
| `String` | `"type": "string"` |
| `Integer` | `"type": "integer"` |
| `Number` | `"type": "number"` |
| `Boolean` | `"type": "boolean"` |
| `Object` | `"type": "object"` |
| `Array` | `"type": "array"` |

Common optional constraints include:

- `description`;
- `required`;
- string `enumValues`;
- numeric `minimum` and `maximum`;
- string `minLength` and `maxLength`.

Unknown arguments are rejected by default. Pass `true` as the second argument
only when the Tool intentionally accepts additional properties:

```cpp
params.inputSchema_jsonObj =
    CppMcpServer::ToolHelper::objectSchemaJsonObj(properties, true);
```

A Tool with no arguments can use:

```cpp
params.inputSchema_jsonObj = CppMcpServer::ToolHelper::emptyObjectSchemaJsonObj();
```

The helper rejects duplicate names and incompatible constraints with
`std::invalid_argument`.

### What the schema helper does not cover

It intentionally does not model every JSON Schema 2020-12 keyword. Provide a
serialized schema directly when you need:

- nested property definitions;
- array item schemas;
- `$defs` or `$ref`;
- `oneOf`, `anyOf`, or conditional schemas;
- custom extension keywords such as complex header mappings.

The library validates either form during Tool construction.

---

## 3. Read common Tool arguments

The server validates `tools/call` arguments against the Tool schema before
calling `execute()`. `JsonHelper` then provides JSON-library-neutral access to
common fields:

```cpp
#include "common/helper/JsonHelper.h"

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
AddNoteTool::execute(const CppMcp::InputContext &context,
                     const std::string &arguments_jsonObj) {
  (void)context;

  const std::string title =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "title")
          .value_or(std::string());
  const std::string body =
      CppMcp::JsonHelper::stringMember(arguments_jsonObj, "body")
          .value_or(std::string());

  // Application work...
}
```

Available accessors include:

| Helper | Result |
| --- | --- |
| `hasMember` | Whether any value is present, including JSON null |
| `memberJsonVal` | Owned arbitrary JSON string |
| `objectMemberJsonObj` | Owned JSON-object string |
| `stringMember` | `std::optional<std::string>` |
| `signedIntegerMember` | `std::optional<std::int64_t>` |
| `unsignedIntegerMember` | `std::optional<std::uint64_t>` |
| `numberMember` | finite `std::optional<double>` |
| `booleanMember` | `std::optional<bool>` |
| `stringArrayMember` | `std::optional<std::vector<std::string>>` |

Wrong types, missing fields, or malformed input produce an empty value. The
helpers never expose an internal DOM pointer or reference.

This helper is in namespace `CppMcp::JsonHelper`, not `CppMcpServer`, because
client applications can use the same functions for object-valued Tool results,
custom MRTR params, extension data, and other application-defined open JSON.

`stringArrayMember()` returns an engaged empty vector for a valid empty array
and `std::nullopt` for a missing, malformed, non-array, or mixed-type value.
That preserves ordinary JSON semantics in one lookup:

```cpp
const std::optional<std::vector<std::string>> tags =
    CppMcp::JsonHelper::stringArrayMember(arguments_jsonObj, "tags");
if (!tags.has_value()) {
  return CppMcp::CallToolResult::makeText(
      "tags must be an array of strings", std::nullopt, true);
}
```

The same functions work with `MethodHandler::handle()` params:

```cpp
CppMcpServer::MethodHandler::Result ExampleHandler::handle(
    const CppMcpServer::RequestContext &context,
    const std::string &params_jsonObj) {
  (void)context;
  const std::optional<std::string> query =
      CppMcp::JsonHelper::stringMember(params_jsonObj, "query");
  if (!query.has_value()) {
    return CppMcp::JsonRpcError{-32602, "query must be a string", std::nullopt};
  }
  // ...
}
```

### Parsing cost

Each accessor validates and parses the serialized object independently. That is
simple for one or two fields. If a callback reads many fields, traverses nested
arrays, or handles large payloads, parse once with your application's chosen
JSON library instead.

---

## 4. Build common typed results

The helpers return the same core result structs you would build manually.

### Prompt text

```cpp
#include "server/helper/PromptHelper.h"

return CppMcpServer::PromptHelper::textResult(
    CppMcp::MessageRole::User,
    "Summarize these notes.",
    std::string("Summary prompt"));
```

This creates one `PromptMessage` containing one text `ContentBlock`.

### Text Resource

```cpp
#include "server/helper/ResourceHelper.h"

return CppMcpServer::ResourceHelper::textResult(
    getUri(),
    "Current resource text",
    std::string("text/plain"),
    CppMcp::CacheScope::Public,
    1000);
```

### Blob Resource

```cpp
return CppMcpServer::ResourceHelper::blobResult(
    getUri(),
    base64_data,
    std::string("image/jpeg"));
```

The blob must already use standard Base64. These helpers do not encode bytes.
Both Resource helpers validate the URI immediately, and `blobResult()` also
validates canonical standard Base64. Invalid values throw
`std::invalid_argument` before the result reaches a request handler.

The `ttl_ms` argument is always emitted because MCP 2026-07-28 requires
`ttlMs`. A value of zero means the response is immediately stale; it does not
omit the field.

### Prefix Completion

```cpp
#include "server/helper/CompletionHelper.h"

return CppMcpServer::CompletionHelper::prefixMatches(
    {"brief", "detailed", "bullets"},
    argument_value);
```

Candidate order is preserved. `total` reports all matches and `hasMore` becomes
true if `maximum_values` truncated the returned list. The helper always applies
the MCP maximum of 100 values, even if the caller requests a larger limit.

`CallToolResult::makeText()` already handles the common Tool result case, so
there is intentionally no duplicate Tool-result wrapper:

```cpp
return CppMcp::CallToolResult::makeText(
    "Created note-1",
    R"({"id":"note-1"})");
```

---

## 5. Decode MRTR retry responses

`InputContextHelper` combines response lookup with strict typed MRTR parsing:

```cpp
#include "server/helper/InputContextHelper.h"

if (context.findInputResponseJsonObj("summary") != nullptr) {
  const std::optional<CppMcp::CreateMessageResult> sampled =
      CppMcpServer::InputContextHelper::samplingResponse(
          context, "summary");
  // Handle valid or malformed response.
}
```

The available typed functions are:

- `samplingResponse`;
- `elicitationResponse`;
- `rootsResponse`.

`elicitationResponse` also takes the original `ElicitRequest`, because Form and
URL responses require request-aware validation.

Use `responseJsonObj()` when an extension-defined input response should remain
an owned serialized object string.

---

## 6. Complete Notes example

The server tutorial example demonstrates all helper families:

```text
examples/notes/server/src/NoteTools.cpp
examples/notes/server/src/NoteAdvancedTools.cpp
examples/notes/server/src/NotePrompts.cpp
examples/notes/server/src/NoteResources.cpp
```

The helpers are also compiled by the clean installed-package consumer, which
does not include or link a JSON library.

---

## Checkpoint

You should now be able to decide:

1. whether a common Tool schema fits `ToolHelper`;
2. whether a few fields fit `JsonHelper`;
3. when a full application JSON parser is clearer;
4. how to build common Prompt, Resource, and Completion results;
5. how to decode typed MRTR retry responses.

For implementation architecture and contribution rules, continue with
[Server Helper Architecture](../contributor/09_server_helper_architecture.md).

Next: [Chapter 14 — Custom Methods and Experimental Capabilities](14_custom_methods_and_experimental_capabilities.md).
