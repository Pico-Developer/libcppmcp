# Chapter 07 — Multi Round-Trip Requests

Sometimes the server cannot finish because it needs something only the client
can provide:

- a model sample;
- user input;
- the client's allowed roots;
- input defined by an MCP extension.

MCP represents this with **Multi Round-Trip Requests (MRTR)**.

> **2026-07-28 deprecation note:** sampling and roots remain valid members of
> the canonical `InputRequest` / `InputResponse` unions, so the library supports
> and types them. Both are deprecated by SEP-2577 for eventual removal.
> Elicitation is not deprecated.

---

## 1. The original request pauses

The server does not send an ordinary server-initiated JSON-RPC request. It
returns an `input_required` result:

```mermaid
sequenceDiagram
    participant App
    participant Client as MCPClient
    participant Server
    participant Model

    App->>Client: callTool("summarize")
    Client->>Server: tools/call id=100
    Server-->>Client: input_required + sampling request
    Client-->>App: SamplingRequest(handle 7, inputHandle 50)
    App->>Model: run sampling
    Model-->>App: sampled result
    App->>Client: provideInput(50, result)
    Client->>Server: tools/call retry id=101
    Server-->>Client: complete result
    Client-->>App: RequestCompleted(handle 7)
```

The wire ids change, but the application-facing `RequestHandle` stays `7`.

---

## 2. Declare capabilities before construction

The server must not request input your client did not declare.

```cpp
info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
info.capabilities.elicitation = CppMcp::ClientElicitationCapabilities();
info.capabilities.roots_jsonObj = std::string("{}");
```

Additional sampling support:

```cpp
info.capabilities.sampling->tools_jsonObj = std::string("{}");
info.capabilities.sampling->context_jsonObj = std::string("{}");
```

An empty `ClientElicitationCapabilities` means Form mode only. Declare URL
mode explicitly:

```cpp
info.capabilities.elicitation->url_jsonObj = std::string("{}");
```

Only declare a capability when your callback can actually fulfill it.

---

## 3. Read an MRTR event

All MRTR input events contain:

- the original logical `requestHandle`;
- an `inputHandle`;
- original `userData`;
- the input request `method`;
- `key`, `request`, and optional `requestState` fields in
  `event.data_jsonval`.

`InputRequestEventHelper` parses standard requests and returns owned typed
values:

```cpp
#include "client/helper/InputRequestEventHelper.h"

const std::optional<CppMcp::InputRequest> request =
    CppMcpClient::InputRequestEventHelper::inputRequest(event);
```

Usually you can use the narrower helper that matches the event:

- `sampling(event)` returns `CreateMessageRequest`;
- `elicitation(event)` returns `ElicitRequest`;
- `roots(event)` returns `ListRootsRequest`;
- `custom(event)` returns `CustomInputRequest`.

`requestJsonObj(event)` and `paramsJsonObj(event)` remain available as neutral
object strings when an extension needs its complete serialized request. Parse
the returned string with your application's chosen JSON library.

Do not parse or modify `requestState`. It is opaque server state. `MCPClient`
stores and echoes it automatically on retry.

---

## 4. Fulfill elicitation

An elicitation asks the client to collect user input.

```cpp
if (event.type ==
    CppMcpClient::ClientEventType::ElicitationRequest) {
  const std::optional<CppMcp::ElicitRequest> request =
      CppMcpClient::InputRequestEventHelper::elicitation(event);
  if (!request.has_value()) {
    return;
  }

  std::cout << request->message << '\n';

  CppMcp::ElicitResult result;
  result.action = CppMcp::ElicitationAction::Accept;
  result.content = std::map<std::string, CppMcp::ElicitationValue>();
  (*result.content)["name"] = std::string("Ada");

  client.provideInput(
      event.inputHandle, CppMcp::InputResponse{std::move(result)});
}
```

`request->mode` is `Form` or `Url`. Form requests carry
`requestedSchema_jsonObj`; URL requests carry `url`.

`ElicitResult::content` is optional because URL-mode acceptance must omit it.
For an accepted Form response, assign a map before adding submitted values.
Supported values are strings, signed/unsigned integers, booleans, and vectors
of strings. Keep an empty map when the requested schema permits an empty form;
it is preserved as an empty object on the wire. Content is valid only with
`Accept`; decline and cancel responses must omit it.

`provideInput()` validates the response against the original request. Accepted
form content must match `requestedSchema_jsonObj`; URL-mode responses must omit
`content`. A malformed response returns `false` without consuming the input
handle, so your application can correct and retry it.

If the user declines:

```cpp
CppMcp::ElicitResult result;
result.action = CppMcp::ElicitationAction::Decline;
client.provideInput(
    event.inputHandle, CppMcp::InputResponse{std::move(result)});
```

---

## 5. Fulfill roots

Roots describe files or directories the client permits the server to consider.

```cpp
if (event.type == CppMcpClient::ClientEventType::RootsRequest) {
  const std::optional<CppMcp::ListRootsRequest> request =
      CppMcpClient::InputRequestEventHelper::roots(event);
  if (!request.has_value()) {
    return;
  }

  CppMcp::Root root;
  root.uri = "file:///home/user/project";
  root.name = "Current project";

  CppMcp::ListRootsResult result;
  result.roots.push_back(std::move(root));

  client.provideInput(
      event.inputHandle, CppMcp::InputResponse{std::move(result)});
}
```

Only return roots the user or application has authorized.

---

## 6. Fulfill sampling

Sampling asks the client to run its model. The request describes messages,
token limits, preferences, and optional Tool use.

```cpp
if (event.type ==
    CppMcpClient::ClientEventType::SamplingRequest) {
  const std::optional<CppMcp::CreateMessageRequest> request =
      CppMcpClient::InputRequestEventHelper::sampling(event);
  if (!request.has_value()) {
    return;
  }

  // Send request->params.messages to your model layer.
  const std::string model_text = "Sampled answer";

  CppMcp::CreateMessageResult result;
  result.role = CppMcp::MessageRole::Assistant;
  result.contents.push_back(
      CppMcp::SamplingContent::makeText(model_text));
  result.model = "application-model";
  result.stopReason = "endTurn";

  client.provideInput(
      event.inputHandle, CppMcp::InputResponse{std::move(result)});
}
```

Your application remains responsible for:

- selecting the model;
- enforcing user consent;
- applying model safety policy;
- honoring or rejecting requested Tools;
- controlling cost and token limits.

The MCP client only coordinates the protocol round trip.

Sampling messages may contain text, image, audio, Tool-use, or Tool-result
content. Tool uses belong to assistant messages. Tool results belong to user
messages, cannot be mixed with other content types in that message, and must
resolve the preceding assistant Tool-use ids before the conversation
continues. The typed parser rejects violations before dispatching the event.

---

## 7. Multiple inputs in one round

One `input_required` result can contain several entries:

```json
{
  "sample": {
    "method": "sampling/createMessage",
    "params": {}
  },
  "roots": {
    "method": "roots/list"
  }
}
```

The client emits one event per entry. The original request retries only after
every pending input has been answered.

```mermaid
flowchart TD
    Required["input_required"] --> Sample["SamplingRequest<br/>inputHandle 10"]
    Required --> Roots["RootsRequest<br/>inputHandle 11"]
    Sample --> SAnswer["provideInput(10)"]
    Roots --> RAnswer["provideInput(11)"]
    SAnswer --> Ready{"All answered?"}
    RAnswer --> Ready
    Ready -->|yes| Retry["Retry original request"]
```

Responses may be supplied in any order.

The typed `provideInput` overload verifies that the response variant matches the
pending request method. A roots response cannot accidentally satisfy a sampling
request. There is one response path for both standard and custom requests.

---

## 8. Reject an input

If application policy forbids the request:

```cpp
client.rejectInput(
    event.inputHandle,
    R"({"message":"User denied model access"})");
```

This ends the original logical request with `RequestFailed`.

Use `rejectInput()` for application rejection. Use `provideInput()` with a
protocol-defined decline result when that input method defines one and you want
the server to continue handling the decline.

---

## 9. Extension-defined `CustomRequest`

An MCP extension may define another MRTR input method.

First declare the extension:

```cpp
info.capabilities.extensions_jsonObj["com.example/custom-request"] =
    std::string("{}");
```

Then handle it:

```cpp
if (event.type == CppMcpClient::ClientEventType::CustomRequest &&
    event.method == "com.example/confirm") {
  const std::optional<CppMcp::CustomInputRequest> request =
      CppMcpClient::InputRequestEventHelper::custom(event);
  if (!request.has_value()) {
    return;
  }

  client.provideInput(
      event.inputHandle,
      CppMcp::InputResponse{
          R"({"approved":true})"});
}
```

`CustomRequest` is emitted only for a structurally valid generic request:

- the input entry is an object;
- `method` is a non-empty string;
- `params`, when present, is an object.

Malformed input entries fail the logical request instead of reaching your
callback.

### Custom request versus generic notification

| Event | Requires response? | Has `inputHandle`? | Effect |
| --- | --- | --- | --- |
| `CustomRequest` | Yes | Yes | Pauses an MRTR workflow. |
| `GenericNotification` | No | No | Delivers a fire-and-forget update. |

---

## 10. Timeouts and cancellation during MRTR

The logical request timeout also applies while waiting for input. If the
application does not answer in time, the terminal event is `RequestTimedOut`.

Cancelling the original `RequestHandle`:

```cpp
client.cancel(original_handle);
```

does all of the following:

- removes pending input handles;
- prevents a retry;
- emits one `RequestCancelled`;
- causes later `provideInput()` calls with those handles to return false.

Stopping the client performs the same cleanup for every active workflow.

---

## 11. Keep input handles local to the event

Do not persist an `InputHandle` after:

- `provideInput()` returned true;
- `rejectInput()` returned true;
- the original request ended;
- the client stopped.

Handles remain numerically unique, but an inactive handle is rejected.

---

## Checkpoint

You should now understand:

1. why MRTR uses retries rather than direct server-initiated JSON-RPC;
2. why the logical handle stays stable;
3. how to fulfill sampling, elicitation, and roots;
4. how multiple input events join before retry;
5. when to reject input;
6. how `CustomRequest` supports extension methods safely.

Next: [Chapter 08 — Tasks](08_tasks.md).
