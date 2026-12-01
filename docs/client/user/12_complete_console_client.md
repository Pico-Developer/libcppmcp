# Chapter 12 — The Complete Console Client

You have learned each client feature separately. This chapter shows how the
pieces fit together in one compiling program.

The complete source is:

```text
examples/console/client/src/main.cpp
```

Build it with:

```bash
cmake -S . -B build/docs \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/docs --target console_client --parallel 8
```

---

## 1. Final architecture

```mermaid
flowchart TD
    Main["main()"] --> App["ConsoleApplication"]
    App --> Config["ConsoleApplication::makeCreateInfo()"]
    App --> Client["MCPClient"]
    Client --> Callback["eventCallback"]
    Callback --> App

    App --> Discover["discover()"]
    Discover --> Server["MCP server"]
    Server --> Tools["tools/list result"]
    Tools --> App

    Server --> Sampling["SamplingRequest"]
    Server --> Elicitation["ElicitationRequest"]
    Server --> Roots["RootsRequest"]
    Server --> Custom["CustomRequest"]
    Sampling --> App
    Elicitation --> App
    Roots --> App
    Custom --> App
```

`ConsoleApplication` owns the client and all state referenced by callbacks.

---

## 2. Bind the callback directly to the application

`ClientCreateInfo` must be complete before `MCPClient` is constructed, but the
callback should call `ConsoleApplication::onEvent()`. The application solves
both requirements itself:

```cpp
class ConsoleApplication {
 public:
  ConsoleApplication(int argc, char **argv)
      : client_(makeCreateInfo(argc, argv, this)) {}

 private:
  static ClientCreateInfo makeCreateInfo(
      int argc, char **argv, ConsoleApplication *application);

  void onEvent(MCPClient &client, const ClientEvent &event);

  MCPClient client_;
};
```

`makeCreateInfo()` binds the callback directly to the member function:

```cpp
info.eventCallback =
    std::bind(&ConsoleApplication::onEvent,
              application,
              std::placeholders::_1,
              std::placeholders::_2);
```

`main()` is now small:

```cpp
int main(int argc, char **argv) {
  ConsoleApplication app(argc, argv);
  app.run();
  return app.exitCode();
}
```

This is safe because:

- constructing `MCPClient` stores the callback but does not invoke it;
- `run()` calls `start()` only after `ConsoleApplication` construction ends;
- `client_` is owned by the same object that receives the callback;
- `stop()` drains callbacks before destruction.

There is no forwarding class and no external application pointer to maintain.

The complete example also has no application JSON-library dependency. It uses
typed event helpers for standard MCP data, `std::string("{}")` for empty
objects, and reviewed literals for its two small extension-defined payloads.
That is often simpler than parsing every event.

---

## 3. Parse command-line transport selection

HTTP:

```bash
console_client --http http://127.0.0.1:8080/mcp
```

Stdio:

```bash
console_client --stdio /path/to/server --stdio
```

The configuration function maps those arguments to:

```cpp
info.transportKind = CppMcp::TransportKind::StreamableHttp;
info.serverUrl = argv[2];
```

or:

```cpp
info.transportKind = CppMcp::TransportKind::Stdio;
info.command = {/* server executable and arguments */};
```

The application code after construction is transport-independent.

---

## 4. Declare capabilities

The complete client declares:

```cpp
info.capabilities.roots_jsonObj = std::string("{}");
info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
info.capabilities.elicitation = CppMcp::ClientElicitationCapabilities();
info.capabilities.extensions_jsonObj["com.example/custom-request"] =
    std::string("{}");
```

That means its callback must understand the matching events.

Do not copy these declarations blindly into a real client. Declare only the
features your application genuinely implements.

---

## 5. The application run loop

```cpp
void ConsoleApplication::run() {
  client_.start();
  if (client_.discover() == 0) {
    finish(1, "The client did not start.");
  }

  std::unique_lock<std::mutex> lock(mutex_);
  while (!finished_) {
    condition_.wait(lock);
  }
  lock.unlock();
  client_.stop();
}
```

Line by line:

1. `start()` creates a fresh run.
2. `discover()` submits asynchronous work.
3. The main thread waits on application state, not inside `MCPClient`.
4. A callback eventually calls `finish()`.
5. The owner thread calls `stop()`.
6. Stop drains every callback before returning.

This is a small console event loop. A GUI would use its framework event loop
instead of a condition variable.

---

## 6. Event dispatch

The example uses a `switch`:

```cpp
switch (event.type) {
  case EventType::Discovery:
    handleDiscovery(event);
    return;

  case EventType::RequestCompleted:
    handleCompleted(event);
    return;

  case EventType::SamplingRequest:
    provideSampling(event);
    return;

  // ...
}
```

Benefits:

- every public enum value is considered;
- related logic moves into small methods;
- the callback remains readable;
- adding a new event produces a clear code-review change.

For a large app, dispatching into a typed application event queue may be better
than doing work directly.

---

## 7. Discovery drives the next action

```cpp
void ConsoleApplication::handleDiscovery(MCPClient &client,
                                         const ClientEvent &event) {
  if (DiscoveryEventHelper::hasCapability(event, "tools")) {
    client.listTools();
    return;
  }
  finish(0, "The server has no Tools; discovery is complete.");
}
```

The example does not call `tools/list` unless discovery advertises Tools.

A richer client could conditionally load:

- Tools;
- Resources and Templates;
- Prompts;
- Completion UI;
- task support.

---

## 8. Print the Tool list

```cpp
void ConsoleApplication::handleCompleted(const ClientEvent &event) {
  if (event.method == "tools/list") {
    for (const std::string &name : ToolsEventHelper::names(event)) {
      std::cout << name << '\n';
    }
    finish(0, "Finished.");
  }
}
```

The handler checks the method, then delegates standard field extraction to the
optional helper. Raw `event.data_jsonval` remains available for richer
metadata.

---

## 9. Placeholder MRTR implementations

The tutorial example demonstrates protocol plumbing but does not integrate a
real model or user interface.

Sampling:

```cpp
CppMcp::CreateMessageResult result;
result.role = CppMcp::MessageRole::Assistant;
result.contents.push_back(CppMcp::SamplingContent::makeText(
    "This tutorial fixture does not call a real model."));
result.model = "tutorial-placeholder";
```

Elicitation:

```cpp
CppMcp::ElicitResult result;
result.action = CppMcp::ElicitationAction::Decline;
```

Roots:

```cpp
CppMcp::ListRootsResult result;
```

Custom request:

```cpp
CppMcp::InputResponse response{
    R"({"supported":false})"};
```

Replace these methods in your application:

- connect sampling to your model layer;
- display elicitation in your UI;
- return authorized filesystem roots;
- implement only documented custom extension methods.

The complete source explicitly includes `common/MRTR.h`, obtains owned typed
canonical requests from `InputRequestEventHelper`, wraps each standard or
custom result in `CppMcp::InputResponse`, and calls the single typed
`provideInput` method. No public MRTR operation requires `jsoncons`.

---

## 10. Error handling and finish

```cpp
case EventType::TransportError:
case EventType::RequestFailed:
case EventType::RequestTimedOut:
case EventType::RequestCancelled:
  finish(1, "Client operation failed: " + event.data_jsonval);
  return;
```

`finish()` is synchronized:

```cpp
void ConsoleApplication::finish(int exit_code, std::string message) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_) {
    return;
  }
  exit_code_.store(exit_code);
  message_ = std::move(message);
  finished_ = true;
  condition_.notify_all();
}
```

Several callbacks can race to finish. Only the first wins.

---

## 11. Extend the example gradually

Recommended exercises:

### Exercise 1 — Resources

After discovery:

```cpp
client_.listResources();
```

Print each URI, then read the first one.

### Exercise 2 — Prompts

Call `listPrompts()`, select a Prompt, build arguments, and call `getPrompt()`.

### Exercise 3 — Progress

Call a slow Tool with `_meta.progressToken` and print `Progress` events.

### Exercise 4 — Subscription

Open `listen()` for Tool list changes. Refresh Tools when
`ToolsListChanged` arrives.

### Exercise 5 — Tasks

Declare the tasks extension, detect `resultType: "task"`, and poll with
`getTask()`.

### Exercise 6 — Restart

After the first workflow:

```cpp
client_.stop();
client_.start();
client_.discover();
```

Verify the second run has fresh transport state and new request handles.

---

## 12. Complete source

Read the actual source now:

- [`CMakeLists.txt`](../../../examples/console/client/CMakeLists.txt)
- [`src/main.cpp`](../../../examples/console/client/src/main.cpp)

The source is compiled when `CPPMCP_BUILD_PROFILE=examples`, preventing documentation
drift.

---

## 13. Final client checklist

Before building your real application:

- choose the correct transport;
- set stable client name/version;
- declare only implemented capabilities;
- install one thread-safe event callback;
- check every returned request handle;
- correlate terminal events;
- distinguish notifications from MRTR input;
- keep `userData` alive;
- implement timeout and cancellation UX;
- call stop from an owner/application thread;
- test stop/start with in-flight work;
- run both stdio and HTTP integration tests;
- keep custom transport and extension behavior documented.

---

## You are ready

You now have the complete mental and practical model for `MCPClient`:

- non-blocking calls;
- event correlation;
- all primary server surfaces;
- notifications and subscriptions;
- MRTR and custom requests;
- Tasks;
- restartable lifecycle;
- transport extension;
- errors, timeouts, and concurrency;
- build and test workflow.

Next: [Chapter 13 — A Client for the 3D Math Server](13_3d_math_client.md).

Return to the [Client Guide Index](00_start_here.md) whenever you
need the chapter map.
