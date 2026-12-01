# Chapter 02 — Getting Started

In this chapter you will build and run the **smallest possible** MCP server, then
add the one piece of shared state our notes server needs. By the end you will
have sent your first real request and seen a real reply.

If you have not read [Chapter 01](01_mcp_concepts_primer.md), read it first — this
chapter assumes you know what a client, a server, `_meta`, and discovery are.

---

## 1. What you need installed

`libCppMcp` is a C++17 library. To build it and your server you need:

- a C++17 compiler (recent clang or gcc);
- CMake 3.15 or newer;
- the POCO libraries (`Net`, `NetSSL`, `Crypto`, `Foundation`) and
  OpenSSL;
- Python 3.10+ with `pytest` (only to run the test suite).

On macOS:

```bash
brew install cmake ninja poco openssl@3
python3 -m pip install pytest
```

On Ubuntu/Debian:

```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake ninja-build libpoco-dev libssl-dev python3-pytest
```

Do not worry if this list looks long; you install it once. Chapter 10 covers
building in detail. For now, just get these in place.

---

## 2. The smallest server

Here is a complete MCP server. It does nothing useful yet — it has no tools — but
it is a valid server that a client can discover and connect to.

```cpp
#include "server/MCPServer.h"

int main() {
  // Describe the server once, up front, in a ServerCreateInfo.
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "notes-server";
  info.implementation.version = "1.0.0";

  // Create the server from that description.
  CppMcpServer::MCPServer server(std::move(info));

  // Start the transport loop. This blocks: it reads requests from stdin and
  // writes replies to stdout until the input closes.
  server.start();
  return 0;
}
```

That is the whole program. Let's read it line by line:

- `#include "server/MCPServer.h"` pulls in the main class you interact with.
- `CppMcpServer::ServerCreateInfo info;` is a plain struct holding **all** the
  server's configuration. You fill in the fields you care about and pass it to
  the constructor. Everything the server needs is supplied once, here — there
  are no post-construction setters to forget.
- `info.implementation` is the typed MCP `Implementation` record shown to the
  client during discovery. Its `name` and `version` fields are required.
  Everything in the library lives in the `CppMcpServer` namespace.
- `server.start();` begins listening. With the default `info`, the server uses
  the **stdio** transport (Chapter 01, section 7).
- `start()` blocks until input closes or another thread calls `server.stop()`.
  `stop()` is terminal for that server instance and waits for admitted work to
  drain; construct a new server if you need another run.

```mermaid
flowchart LR
    stdin["stdin<br/>(requests in)"] --> Server["MCPServer<br/>notes-server 1.0.0"]
    Server --> stdout["stdout<br/>(replies out)"]
```

---

## 3. Choosing a transport

The transport is selected by fields on the same `ServerCreateInfo`. To listen on
an HTTP port instead of stdio:

```cpp
#include "server/MCPServer.h"

int main() {
  CppMcpServer::ServerCreateInfo info;
  info.implementation.name = "notes-server";
  info.implementation.version = "1.0.0";
  info.transportKind = CppMcp::TransportKind::StreamableHttp;
  info.port = 8080;

  CppMcpServer::MCPServer server(std::move(info));
  server.start();
  return 0;
}
```

`CppMcp::TransportKind::Stdio` (the default),
`CppMcp::TransportKind::StreamableHttp`, and
`CppMcp::TransportKind::Custom` are the three choices; `port` applies only to
HTTP. Start with stdio while learning—it is the simplest to test. The finished
example server accepts a `--stdio` or `--http --port N` flag so you can switch
at run time; you will see that in Chapter 11.

### A custom transport

Use a custom transport when your application already owns another byte channel,
such as a message bus, embedded IPC system, or platform-specific socket layer:

```cpp
#include "server/Transport/Transport.h"

class MyTransport final : public CppMcpServer::Transport {
 public:
  bool sendMessage(std::string_view stream_key,
                   std::string_view message_jsonObj) override {
    // Both views expire when this function returns. Copy before queueing.
    return writeToApplicationChannel(std::string(stream_key),
                                     std::string(message_jsonObj));
  }

  void start() override {
    // Your blocking event loop calls handleInbound() for each complete
    // serialized JSON-RPC message.
    runApplicationEventLoop();
  }

  void handleInbound(std::string request_jsonObj) {
    AdmitOutcome outcome = admitRequest(
        "custom", request_jsonObj, [](std::string_view payload_jsonval) {
          CppMcpServer::AuthContext context;
          context.transport = "custom";
          context.payload_jsonval = std::string(payload_jsonval);
          return context;
        });

    if (outcome.action == AdmitAction::Reject) {
      if (outcome.denial_jsonObj.has_value()) {
        sendMessage(outcome.stream_key, *outcome.denial_jsonObj);
      }
      return;
    }

    if (outcome.action == AdmitAction::DispatchNoResponse) {
      const MessageHandler handler = messageHandler();
      if (handler && outcome.request_jsonObj.has_value()) {
        (void)handler(*outcome.request_jsonObj);
      }
      return;
    }

    if (outcome.request_jsonObj.has_value()) {
      (void)executeRequestAsync(std::move(*outcome.request_jsonObj));
    }
  }

 private:
  void requestStop() override { stopApplicationEventLoop(); }
  bool writeToApplicationChannel(std::string stream_key,
                                 std::string message);
  void runApplicationEventLoop();
  void stopApplicationEventLoop();
};
```

The omitted `writeToApplicationChannel()`, `runApplicationEventLoop()`, and
`stopApplicationEventLoop()` functions belong to your application.
`admitRequest()` keeps JSON parsing, request validation, authentication,
principal/scope stamping, authorization, and rate limiting inside the library.
Its input is borrowed only for the call; `outcome.request_jsonObj` and
`outcome.denial_jsonObj` are owned strings.

Select the instance during server construction:

```cpp
auto transport = std::make_shared<MyTransport>();
info.transportKind = CppMcp::TransportKind::Custom;
info.customTransport = transport;
```

For an embedded HTTP service, the owner can run the blocking transport on one
thread and stop it from its control thread:

```cpp
std::thread server_thread([&server] { server.start(); });

// Later, after the application receives its own shutdown signal:
server.stop();
server_thread.join();
```

The library does not install process-wide SIGINT/SIGTERM handlers. Your
application owns signal policy and can translate it into a safe `stop()` call.

---

## 4. Describe your server

During discovery the client shows the user your server's name and, optionally, a
friendly title and instructions. These are also fields on `ServerCreateInfo`:

```cpp
info.implementation.title = "Notes Server";
info.instructions =
    "Use add_note/delete_note to manage notes, resources to read them, and "
    "summarize_notes to build a summary prompt.";
```

`instructions` is a hint to the client about how to use your server — think of it
as a short README the model can read. Because this metadata never changes after
the server is created, it lives in `ServerCreateInfo` rather than in setters.
Other typed identity fields are
`implementation.description`, `implementation.websiteUrl`, and
`implementation.icons`. Invalid website URIs or icon descriptors are rejected
when the server is constructed.

---

## 5. Run it and say hello

Once built (Chapter 10 shows the build commands; the example server compiles to
`notes_server`), you can talk to it by piping a JSON-RPC request into it.

Most clients in this guide send `server/discover` first because it is the
easiest way to learn the server's identity, supported versions, and
capabilities. The protocol does not require a client to discover first: a
client may call another method immediately and handle an unsupported-version
error. Servers, however, **must** implement `server/discover`.

Like every request in this stateless protocol, discovery carries a `_meta`
block. `protocolVersion` and `clientCapabilities` are required. The example
also supplies the optional, recommended `clientInfo`:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "method": "server/discover",
  "params": {
    "_meta": {
      "io.modelcontextprotocol/protocolVersion": "2026-07-28",
      "io.modelcontextprotocol/clientInfo": { "name": "demo", "version": "1" },
      "io.modelcontextprotocol/clientCapabilities": {}
    }
  }
}
```

The reply describes your server. Capabilities are truthful snapshots: a surface
appears only when you registered something that can serve it. At this early
point no Tools, Resources, Prompts, Completion Providers, or task-capable Tools
exist yet, so `capabilities` is empty:

```json
{
  "jsonrpc": "2.0",
  "id": "1",
  "result": {
    "resultType": "complete",
    "_meta": {
      "io.modelcontextprotocol/serverInfo": {
        "name": "notes-server",
        "version": "1.0.0",
        "title": "Notes Server"
      }
    },
    "capabilities": {},
    "supportedVersions": ["2026-07-28"],
    "ttlMs": 0,
    "cacheScope": "public"
  }
}
```

As later chapters register objects, discovery starts advertising the matching
surface. For example, the first Tool adds wire field `capabilities.tools`; the
first task-capable Tool also adds
`capabilities.extensions["io.modelcontextprotocol/tasks"]` on the wire. In the
typed C++ model, that map is named `extensions_jsonObj`.

You just completed a full request/response round trip. Everything else in this
guide is adding more methods the client can call.

> **Try breaking it on purpose:** remove the `_meta` block and send the request
> again. You will get an error: `params._meta is required for all requests`.
> That is the stateless rule from Chapter 01 being enforced — every request,
> discovery included, carries `_meta`.

---

## 6. The shared state: `NoteStore`

Our server needs somewhere to keep notes. We use a tiny in-memory class,
`NoteStore`. Two things make it worth looking at closely.

First, **requests can run at the same time**, so shared data must be protected
with a lock. Second, the store is the *single source of truth* — every tool,
resource, and prompt we add later reads from or writes to this one object.

Here is the core of it (full file:
[`examples/notes/server/include/NoteStore.h`](../../../examples/notes/server/include/NoteStore.h)):

```cpp
class NoteStore {
public:
  std::string add(const std::string &title, const std::string &body) {
    std::lock_guard<std::mutex> lock(mutex_);      // lock while we touch the map
    const std::string id = "note-" + std::to_string(next_id_++);
    notes_[id] = Note{id, title, body};
    return id;
  }

  bool remove(const std::string &id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return notes_.erase(id) > 0;
  }

  std::optional<Note> get(const std::string &id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = notes_.find(id);
    if (it == notes_.end()) return std::nullopt;
    return it->second;
  }

  std::vector<Note> list() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Note> out;
    for (const auto &kv : notes_) out.push_back(kv.second);
    return out;
  }

private:
  mutable std::mutex mutex_;
  std::map<std::string, Note> notes_;
  std::uint64_t next_id_ = 1;
};
```

Every method that reads or writes `notes_` first takes `std::lock_guard<std::mutex>
lock(mutex_);`. That single line means "only one thread at a time may run the
rest of this function." Without it, two simultaneous `add_note` calls could
corrupt the map.

```mermaid
flowchart TD
    T1["Request A: add_note"] --> L{"mutex_"}
    T2["Request B: add_note"] --> L
    L -->|one at a time| M[("notes_ map")]
```

> **Beginner mistake to avoid:** sharing data between requests without a lock.
> If your server ever crashes randomly under load, an unprotected shared
> container is the first thing to check.

We create exactly one `NoteStore` and hand a shared pointer to each capability:

```cpp
auto store = std::make_shared<NotesServerExample::NoteStore>();
```

`std::make_shared` creates the object and lets several owners share it safely; it
is freed automatically when the last owner goes away.

---

## 7. Where we are

You now have:

- a valid MCP server that builds and runs;
- an understanding of the discover → reply round trip;
- the shared `NoteStore` every later chapter will use.

Next we make the server actually *do* something: in
[Chapter 03 — Tools and Tasks](03_tools_and_tasks.md) we add `add_note` and
`delete_note` so the model can create and remove notes.
