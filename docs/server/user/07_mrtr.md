# Chapter 07 — Multi Round-Trip Requests (MRTR)

Sometimes your server cannot finish a request on its own. To summarize notes with
AI, it needs the **model** — but remember from Chapter 01 that the server never
talks to the model. Only the **client** can. So the server must *ask the client*
to do something and then continue.

MCP's pattern for this is **MRTR: Multi Round-Trip Requests**. It covers three
client-owned abilities:

- **sampling** — run the model;
- **elicitation** — show the user a form and collect input;
- **roots** — ask which directories/files the client exposes.

This chapter adds an `ai_summarize` tool that uses sampling.

> **2026-07-28 deprecation note:** sampling and roots are still valid members
> of the canonical MRTR union and remain supported by this library, but
> SEP-2577 deprecates both for eventual removal. Elicitation is not deprecated.

---

## 1. Why not just call the client?

You might expect the server to send the client a "please sample" request
directly. MCP deliberately does **not** do that. Instead, the server *pauses* by
returning a special result that says "I need input," and the client fulfills it
and **retries the same request** with the answer attached.

```mermaid
sequenceDiagram
    participant Client
    participant Model
    participant Tool as ai_summarize

    Client->>Tool: tools/call ai_summarize (1st time)
    Tool-->>Client: input_required: please run sampling("Summarize:...")
    Client->>Model: invoke application model API
    Model-->>Client: "Here is the summary..."
    Client->>Tool: tools/call ai_summarize (retry, with the summary attached)
    Tool-->>Client: final result: the summary
```

The same tool runs **twice**: once to ask, once to finish. The library carries
the connection between them for you.

---

## 2. The two phases in code

`ai_summarize`
([`NoteAdvancedTools.cpp`](../../../examples/notes/server/src/NoteAdvancedTools.cpp))
handles both phases in one `execute()`. Read it top to bottom — it checks for the
retry first, then the first-call cases.

```cpp
#include "server/helper/InputContextHelper.h"

std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
AiSummarizeTool::execute(const CppMcp::InputContext &ctx,
                         const std::string &arguments_jsonObj) {
  (void)arguments_jsonObj;
  // Retry phase: the client has performed the sampling and sent the result
  // back under the same key we used ("summary").
  if (ctx.findInputResponseJsonObj("summary") != nullptr) {
    const std::optional<CppMcp::CreateMessageResult> sampled =
        CppMcpServer::InputContextHelper::samplingResponse(
            ctx, "summary");
    // The Notes example uses its application-owned JSON library only to
    // serialize dynamic structuredContent. The typed sampling response above
    // does not expose libCppMcp's private JSON implementation.
    jsoncons::json structured(jsoncons::json_object_arg);
    if (sampled.has_value()) {
      structured["summary"] =
          sampled->contents.empty()
              ? std::string()
              : sampled->contents.front().text().value_or(std::string());
    } else {
      structured["summary"] = "(could not read sampling result)";
    }
    return CppMcp::CallToolResult::makeText(
        structured["summary"].as<std::string>(),
        structured.to_string());
  }

  // If the client cannot sample, degrade gracefully with a plain message
  // instead of asking for input it cannot provide.
  if (!ctx.clientCapabilities.supportsSampling()) {
    jsoncons::json structured(jsoncons::json_object_arg);
    structured["summary"] = "Client cannot sample; no summary produced.";
    return CppMcp::CallToolResult::makeText(
        structured["summary"].as<std::string>(),
        structured.to_string());
  }

  // First phase: build the notes text and ask the client to sample.
  std::string joined;
  for (const Note &note : store_->list())
    joined += "- " + note.title + "\n";

  CppMcp::CreateMessageParams params;
  params.maxTokens = 200;
  params.systemPrompt = std::string("You summarize notes concisely.");
  CppMcp::SamplingMessage msg;
  msg.role = CppMcp::MessageRole::User;
  msg.contents.push_back(
      CppMcp::SamplingContent::makeText("Summarize:\n" + joined));
  params.messages.push_back(std::move(msg));

  // Returning this input_required result pauses the call; the framework sends
  // it to the client, which samples and retries with the answer.
  return CppMcp::requestSampling("summary", params, "summarize-notes");
}
```

Let's break down the three branches, in the order the code checks them.

### Branch 1 — the retry

`ctx.findInputResponseJsonObj("summary")` tells us this is the retry, when the client
has sent back the sampling result under the key `"summary"`.
`InputContextHelper::samplingResponse()` combines that lookup with strict typed
parsing and returns an owned result; your Tool does not need a JSON parser for
the canonical sampling response.

### Branch 2 — graceful fallback

`ctx.clientCapabilities.supportsSampling()` tells us whether *this* request's
client declared the sampling capability. If it did not, we must not ask for
something it cannot do, so we return a plain message instead. This is a hard
rule: never request input a client cannot fulfill.

### Branch 3 — the first ask

We assemble a `CreateMessageParams` and hand it to
`CppMcp::requestSampling`. The helper returns a typed `InputRequiredResult`;
the private wire adapter validates and serializes it. Its three arguments are:

- `"summary"` — the **key** that ties the ask to the answer;
- `params` — what to sample;
- `"summarize-notes"` — an opaque `requestState` string echoed back on retry.

```mermaid
stateDiagram-v2
    [*] --> FirstCall
    FirstCall --> AskClient: client supports sampling
    FirstCall --> PlainAnswer: client cannot sample
    AskClient --> Retry: client returns the sample
    Retry --> Done
    PlainAnswer --> Done
    Done --> [*]
```

---

## 3. The key and requestState

Two identifiers keep MRTR straight:

- The **key** (`"summary"`) labels one input request. If a single call needs two
  samples, you give them different keys and read each back by its key. Think of it
  as a claim ticket.
- The **requestState** is an opaque string the server attaches when it asks, and
  the client echoes back unchanged on retry. It lets the server remember what it
  was doing without storing anything between calls — which fits the stateless
  rule from Chapter 01.

```mermaid
flowchart LR
    Ask["Ask: key='summary'<br/>requestState='summarize-notes'"] --> Client
    Client --> Retry["Retry: inputResponses['summary'] = result<br/>requestState='summarize-notes'"]
    Retry --> Server["Server reads by key,<br/>verifies requestState before use"]
```

---

## 4. A safety note about requestState

You do not always need `requestState`. If the retry's original arguments and
`inputResponses` contain everything your handler needs, omit it. With no
client-carried continuation state, there is nothing extra for the client to
rewrite.

The dangerous case is sending meaningful raw state and trusting it later. For
example, a server may ask the user to approve deleting `report.txt` and send:

```json
{
  "requestState": "{\"path\":\"report.txt\",\"action\":\"delete\"}"
}
```

A malicious client can retry with the path changed to `payroll.db`. If the
server trusts that raw JSON, the approval no longer matches the action.

You have three safe designs:

1. **No state:** reconstruct the continuation from the retry request.
2. **Server-side state:** send an unguessable lookup id and validate its owner,
   method, request, expiry, and consumption status in server storage.
3. **Protected client-carried state:** use the HMAC or AES-GCM helpers below.

The helpers protect client-carried state with a `RequestStateBinding`:

AES-256-GCM protection fails closed unless you supply:

- the MCP protocol version;
- the original method;
- a positive expiry;
- a digest that identifies the original request;
- the exact authenticated principal, or an empty string for an explicitly
  anonymous request.

```cpp
CppMcpServer::RequestStateBinding binding;
binding.protocol_version = "2026-07-28";
binding.method = "tools/call";
binding.principal = ctx.principal;
binding.ttl_seconds = 300;
binding.request_digest = sha256OfStableRequestFields;

std::string protected_state = CppMcpServer::protectRequestStateAes256Gcm(
    plain_state, server_secret_32_bytes_or_longer, binding);
```

Pass the same binding to verification on retry. Empty or incomplete bindings
are rejected, and protected-state size is bounded before decoding. Compute
`request_digest` from stable fields that identify the original operation, such
as the Tool name and original arguments. Exclude retry-only fields such as
`inputResponses` and `requestState`, because those necessarily change.

What each field prevents:

| Field | Prevents |
| --- | --- |
| `protocol_version` | Reusing state under another MCP protocol contract |
| `method` | Using Tool state with a Resource, Prompt, or different method |
| `principal` | Cross-user reuse; empty means anonymous, not “any user” |
| `ttl_seconds` | Replay after the allowed time window |
| `request_digest` | Reusing state with different original arguments/target |

The HMAC helper authenticates the state but does not hide it. Prefer
AES-256-GCM when continuation state contains data that clients must not read.

These fields limit replay to the same protocol version, method, principal,
original request, and TTL. They do **not** make the token single-use. If an
approval, redemption, or destructive action may be consumed only once, retain a
nonce/token identifier server-side and reject subsequent use.

Task input uses a different continuation model. A task keeps any continuation
state inside `TaskManager`; clients see only outstanding `inputRequests` and
answer them through `tasks/update.inputResponses_jsonObj`. They do not receive or echo
task `requestState`.

---

## 5. Elicitation and roots, briefly

Sampling is the most common MRTR flow, but the shape is identical for the others:

- **Elicitation** — ask the user to fill in a form or visit a URL. Build a typed
  `CppMcp::ElicitRequest`, then call
  `CppMcp::requestElicitation(key, request, requestState)`.
- **Roots** — ask the client which files/directories it exposes. Use
  `CppMcp::requestRoots(key, requestState)`.

Check the matching method on `ctx.clientCapabilities` first. Each result comes
back under your chosen key on retry—the same three-branch pattern you just
learned.

For elicitation, check the exact mode:

- `supportsFormElicitation()` accepts an explicit `elicitation.form`
  declaration and the compatibility form `elicitation: {}`;
- `supportsUrlElicitation()` requires an explicit `elicitation.url`
  declaration.

The private adapter rejects a Form request for a URL-only client and a URL
request for a Form-only client.

You may create an extension-defined request with `CustomInputRequest`:

```cpp
CppMcp::CustomInputRequest custom;
custom.method = "com.example/confirm";
custom.params_jsonObj =
    R"({"message":"Continue the operation?"})";

CppMcp::InputRequiredResult required;
required.inputRequests["confirmation"] =
    CppMcp::InputRequest{std::move(custom)};
required.requestState = "confirm-operation";
return required;
```

The method must be nonempty and must not impersonate a canonical MRTR method.
`params_jsonObj`, when present, must contain one serialized JSON object. Malformed
requests and canonical requests unsupported by the current client are rejected
as internal errors; the library never silently drops part of your result.

Form elicitation is the default mode. Serialize its restricted flat JSON Schema
with any JSON library, then assign the complete object:

```cpp
CppMcp::ElicitRequest request;
request.message = "Choose a display name.";
request.requestedSchema_jsonObj =
    R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})";
```

The library validates the canonical restricted schema before it crosses the
wire. Nested objects and arbitrary arrays are not valid form fields.

---

## 6. Where we are

Your server can now collaborate with the client for model calls and user input,
while staying stateless. That completes the functional tour. The remaining
chapters make the server production-ready: in
[Chapter 08 — Authentication and Authorization](08_authentication_authorization.md)
we learn who is calling and control what they may do.
