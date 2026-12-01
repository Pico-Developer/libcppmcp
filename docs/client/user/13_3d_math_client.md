# Chapter 13 — A Client for the 3D Math Server

This sample is a compact end-to-end client that verifies one specific server.
It demonstrates how an application can coordinate multiple non-blocking MCP
requests without turning the public API into synchronous calls.

The complete source is:

[`examples/math3d/client/src/main.cpp`](../../../examples/math3d/client/src/main.cpp)

---

## 1. The workflow

```mermaid
sequenceDiagram
    participant App as Math3D client
    participant MCP as MCPClient
    participant Server as math3d_server

    App->>MCP: start()
    App->>MCP: discover()
    MCP-->>App: Discovery event
    App->>MCP: listTools()
    MCP-->>App: RequestCompleted
    App->>MCP: callTool(add_numbers, 7, 5)
    MCP-->>App: result = 12
    App->>MCP: callTool(multiply_numbers, 6, 7)
    MCP-->>App: result = 42
    App->>MCP: callTool(multiply_matrices_4x4)
    MCP-->>App: inline product
    App->>MCP: callTool(transform_vector)
    MCP-->>App: inline vector
    App->>MCP: callTool(matrix_multiply)
    MCP-->>App: CreateTaskResult
    loop until completed
        App->>MCP: getTask(taskId)
        MCP-->>App: DetailedTask
    end
    App->>MCP: listResources()
    App->>MCP: readResource(math3d://assets/praveen.jpeg)
    MCP-->>App: base64 JPEG blob
```

---

## 2. Fast scalar checks

The sample calls `add_numbers` and `multiply_numbers` first. These small
requests make failures easy to diagnose before the workflow builds matrix
payloads or starts a Task:

```cpp
Poco::JSON::Object arguments;
arguments.set("left", 7);
arguments.set("right", 5);
client.callTool("add_numbers", jsonObject(arguments), &add_numbers_);
```

The sample deliberately uses **POCO JSON**, not the library's private
`jsoncons` implementation. Its local `jsonObject()` function serializes a POCO
object directly into a string:

```cpp
std::string jsonObject(const Poco::JSON::Object &value) {
  std::ostringstream stream;
  value.stringify(stream);
  return stream.str();
}
```

This is the only bridge an application-side JSON library needs. CppMcp sees
serialized JSON; it does not see a POCO class. The multiplication call follows
the same pattern with `6` and `7`.

When the response arrives, `ToolsEventHelper::callResult()` first returns an
owned typed `CallToolResult`. The sample parses only its open
`structuredContent` value with POCO JSON:

```cpp
const std::optional<CppMcp::CallToolResult> result =
    CppMcpClient::ToolsEventHelper::callResult(event);
const std::optional<Poco::JSON::Object::Ptr> structured =
    parseObject(*result->structuredContent_jsonval);
```

Use the typed helper before reaching for a parser. Parse only fields that MCP
intentionally leaves open-ended.

---

## 3. Request correlation

Every request receives the address of a stable `Operation` member:

```cpp
client.callTool("transform_vector", arguments, &transform_vector_);
```

When the response arrives:

```cpp
const Operation *operation =
    static_cast<const Operation *>(event.userData);
```

The client switches on `operation->step` instead of comparing every possible
request handle. The pointed-to objects live as long as the application, so
their addresses remain valid.

---

## 4. Declaring Task support

The client opts into the Tasks extension during construction:

```cpp
info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
    std::string("{}");
```

It calls the task-required Tool through the normal API:

```cpp
client.callTool("matrix_multiply", arguments, &start_large_);
```

The first result creates a Task:

```cpp
if (CppMcpClient::TasksEventHelper::isTaskCreated(event)) {
  const std::optional<std::string> task_id =
      CppMcpClient::TasksEventHelper::taskId(event);
}
```

---

## 5. Polling without blocking callbacks

Application callbacks must remain quick. The sample does not sleep inside
`onEvent`. Instead:

1. the callback schedules the next poll;
2. one application-owned polling thread waits for the server hint;
3. that thread calls `client.getTask(task_id)`;
4. the Task response returns through the normal event callback.

```mermaid
flowchart LR
    Callback["MCP event callback"] --> Schedule["schedulePoll(taskId, delay)"]
    Schedule --> Thread["application polling thread"]
    Thread --> Get["client.getTask(taskId)"]
    Get --> Callback
```

This preserves the event-driven API while avoiding a busy loop.

---

## 6. Reading the binary Resource

The client uses the optional Resource helper:

```cpp
const std::vector<std::string> blobs =
    CppMcpClient::ResourcesEventHelper::blobContents(event);
```

It decodes standard Base64:

```cpp
std::string bytes;
CppMcp::base64Decode(blobs.front(), bytes);
```

Then it verifies the JPEG start and end markers. The automated integration test
also compares the installed asset with the committed source image.

---

## 7. Build and run

```bash
cmake -S . -B build/examples -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/examples --target math3d_server math3d_client --parallel
```

Run over stdio:

```bash
./build/examples/client_math3d/math3d_client \
  --stdio ./build/examples/server_math3d/math3d_server --stdio
```

Run the server over HTTP:

```bash
./build/examples/server_math3d/math3d_server --http --port 8080
```

Then run the client:

```bash
./build/examples/client_math3d/math3d_client \
  --http http://127.0.0.1:8080/mcp
```

---

## 8. When no JSON library is needed

The Math3D workflow creates variable-sized matrices and inspects open
`structuredContent`, so a JSON library is useful. Many clients do not need one.

[`examples/console/client/src/main.cpp`](../../../examples/console/client/src/main.cpp)
is the contrasting compiled example. It:

- uses typed discovery and Tool helpers;
- sends empty extension settings with `std::string("{}")`;
- uses short JSON literals only for extension-defined payloads;
- does not include or link any JSON library.

Choose the simplest approach that fits the data:

| Application need | Recommended approach |
| --- | --- |
| Standard MCP result | Use the matching typed helper |
| Empty object | Use `std::string("{}")` |
| Small fixed extension payload | Use a reviewed serialized literal |
| Dynamic open object/value | Use your chosen JSON library, then serialize once |

---

## 9. What to copy into your own client

Reuse these patterns:

- immutable `ClientCreateInfo`;
- one callback supplied during construction;
- stable `userData` tags;
- helper namespaces for common event data;
- an application scheduler or timer for Task polling;
- one final `stop()` after application work is complete.

Do not copy the sample's exact sequence unless your application truly needs a
fixed verification workflow. A real application usually exposes each operation
to a UI, game engine, service, or agent scheduler independently.

The matching server is explained in
[Chapter 12 — A 3D Math Server](../../server/user/12_3d_math_server.md).

Next: [Chapter 14 — Caching and Pagination](14_caching_and_pagination.md).
