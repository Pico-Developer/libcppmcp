# Chapter 02 — Your First Client

In this chapter you will construct an `MCPClient`, start it, discover a server,
print the response, and stop cleanly.

Read [Chapter 01](01_mcp_client_concepts.md) first if `RequestHandle` or
`ClientEvent` is unfamiliar.

---

## 1. What you need

The project requires:

- a C++17 compiler;
- CMake 3.15 or newer;
- POCO Net, NetSSL, Crypto, and Foundation; POCO JSON is needed only for
  the optional Math3D client example;
- OpenSSL-compatible crypto libraries;
- Python and pytest for the repository tests.

The repository build command is:

```bash
./build.sh
```

It packages the public client header at:

```text
out/<platform>/<architecture>/release/include/CppMcp/client/MCPClient.h
```

and the static library at:

```text
out/<platform>/<architecture>/release/lib/libCppMcp.a
```

Chapter 11 explains linking in detail.

---

## 2. The smallest useful client

```cpp
#include "client/MCPClient.h"

#include <iostream>
#include <utility>

void printDiscovery(CppMcpClient::MCPClient &client,
                    const CppMcpClient::ClientEvent &event) {
  if (event.type == CppMcpClient::ClientEventType::Discovery) {
    std::cout << event.data_jsonval << '\n';
  }
  (void)client;
}

int main() {
  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "learning-client";
  info.implementation.version = "1.0.0";
  info.transportKind = CppMcp::TransportKind::StreamableHttp;
  info.serverUrl = "http://127.0.0.1:8080/mcp";
  info.eventCallback = printDiscovery;

  CppMcpClient::MCPClient client(std::move(info));
  client.start();
  client.discover();

  // A real application keeps running until its own shutdown condition.
  // This tiny sample stops immediately, so use Chapter 12 for a complete loop.
  client.stop();
}
```

This compiles, but the immediate `stop()` may cancel discovery before the
response arrives. The example is useful for seeing construction syntax; later
in this chapter we add a small wait mechanism.

---

## 3. Understand `ClientCreateInfo`

The constructor accepts one configuration struct. Its values are fixed for the
life of the client.

### Identity

```cpp
info.implementation.name = "learning-client";
info.implementation.version = "1.0.0";
```

These become the MCP `clientInfo` object included on every request. The typed
`CppMcp::Implementation` also supports optional `title`, `description`,
`websiteUrl`, and `icons`. They are for display and diagnostics, not
authentication.

### Transport

```cpp
info.transportKind = CppMcp::TransportKind::StreamableHttp;
info.serverUrl = "http://127.0.0.1:8080/mcp";
```

The built-in choices are:

| Kind | Required field | Use case |
| --- | --- | --- |
| `StreamableHttp` | `serverUrl` | Connect to an already-running HTTP server. |
| `Stdio` | `command` | Launch and communicate with a local child process. |
| `Custom` | `customTransport` | Integrate an application-defined transport. |

### Event callback

```cpp
void handleClientEvent(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
  // Handle events here.
  (void)client;
  (void)event;
}

info.eventCallback = handleClientEvent;
```

This is the only application callback. It is fixed at construction so it cannot
be replaced while events are in flight.

### Capabilities

Declare only behavior your application can actually fulfill. Known
capabilities use typed optional members:

```cpp
info.capabilities.roots_jsonObj = std::string("{}");
info.capabilities.sampling = CppMcp::ClientSamplingCapabilities();
```

Extensions use a prefixed identifier and a serialized object-string setting:

```cpp
info.capabilities.extensions_jsonObj["com.example/custom-request"] =
    std::string("{}");
```

The `_jsonObj` suffix means the string must hold one complete JSON object, so
you can create the
settings with any JSON library. Malformed serialized values and an unprefixed
extension name such as `"tasks"` are rejected by the constructor because they
do not match MCP `ClientCapabilities`.

---

## 4. Start, discover, stop

The lifecycle is:

```mermaid
stateDiagram-v2
    [*] --> Stopped: construct
    Stopped --> Started: start()
    Started --> Started: requests and events
    Started --> Stopped: stop()
    Stopped --> Started: start() again
    Stopped --> [*]: destruct
```

`start()` prepares a fresh transport and worker set. `discover()` asks the
server which protocol versions and capabilities it supports. `stop()` cancels
unfinished requests, shuts down transport I/O, and drains callbacks.

Discovery is recommended here because it gives the application one capability
snapshot before it starts calling optional surfaces. It is not a required
session handshake: MCP permits a client to call another method first and handle
an unsupported-version error inline. `MCPClient` still sends the configured
protocol version and capabilities on every request.

Calling a request method while stopped returns handle `0`:

```cpp
CppMcpClient::RequestHandle handle = client.listTools();
if (handle == 0) {
  std::cerr << "The client is not started.\n";
}
```

---

## 5. Wait for discovery in a console application

An event-driven GUI already has an event loop. A tiny console program needs a
condition variable so `main()` does not exit too early.

```cpp
#include "client/MCPClient.h"

#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <utility>

struct DiscoveryWaiter {
  std::mutex mutex;
  std::condition_variable condition;
  bool finished = false;
};

void handleDiscovery(DiscoveryWaiter *waiter,
                     CppMcpClient::MCPClient &client,
                     const CppMcpClient::ClientEvent &event) {
  if (event.type != CppMcpClient::ClientEventType::Discovery &&
      event.type != CppMcpClient::ClientEventType::RequestFailed) {
    return;
  }

  std::cout << event.data_jsonval << '\n';
  std::lock_guard<std::mutex> lock(waiter->mutex);
  waiter->finished = true;
  waiter->condition.notify_all();
  (void)client;
}

int main() {
  DiscoveryWaiter waiter;

  CppMcpClient::ClientCreateInfo info;
  info.implementation.name = "learning-client";
  info.implementation.version = "1.0.0";
  info.transportKind = CppMcp::TransportKind::StreamableHttp;
  info.serverUrl = "http://127.0.0.1:8080/mcp";
  info.eventCallback =
      std::bind(handleDiscovery, &waiter, std::placeholders::_1,
                std::placeholders::_2);

  CppMcpClient::MCPClient client(std::move(info));
  client.start();

  const CppMcpClient::RequestHandle discovery = client.discover();
  if (discovery == 0) {
    std::cerr << "Could not submit discovery.\n";
    return 1;
  }

  {
    std::unique_lock<std::mutex> lock(waiter.mutex);
    while (!waiter.finished) {
      waiter.condition.wait(lock);
    }
  }

  client.stop();
  return 0;
}
```

Notice that `discover()` still returns immediately. Only this sample's
application loop waits; `MCPClient` itself remains asynchronous.

---

## 6. What discovery tells you

A successful response resembles:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "resultType": "complete",
    "supportedVersions": ["2026-07-28"],
    "capabilities": {
      "tools": {},
      "resources": {}
    },
    "ttlMs": 0,
    "cacheScope": "public",
    "_meta": {
      "io.modelcontextprotocol/serverInfo": {
        "name": "example-server",
        "version": "1.0.0"
      }
    }
  }
}
```

The entire JSON-RPC response is in `event.data_jsonval`. You may parse it
with your JSON library, or use `DiscoveryEventHelper`:

```cpp
const std::optional<CppMcp::DiscoveryResult> discovery =
    CppMcpClient::DiscoveryEventHelper::result(event);
```

The typed result exposes `supportedVersions`, `capabilities`, optional
`serverInfo`, cache hints, and instructions.

The library does not maintain hidden capability caches. Your application decides
what discovery information to retain. It also does not automatically change
`ClientCreateInfo::protocolVersion` or retry with a version from
`supportedVersions`. This build accepts only its compiled-in supported version;
constructing `MCPClient` with any other non-empty version throws
`std::invalid_argument`.

---

## 7. Try stdio instead

For a local server executable:

```cpp
info.transportKind = CppMcp::TransportKind::Stdio;
info.command = {"/path/to/mcp_server", "--stdio"};
```

On each `start()`, the client launches a fresh child process. On `stop()`, it
closes the child's input, terminates the process if necessary, drains its
stdout/stderr readers, and reaps it.

Do not set both `serverUrl` and `command` and expect automatic selection.
`transportKind` is the source of truth.

---

## Checkpoint

You should now be able to:

1. populate `ClientCreateInfo`;
2. choose HTTP or stdio;
3. start the client;
4. submit discovery;
5. receive a `Discovery` event;
6. stop without leaving work behind.

Next: [Chapter 03 — Events and Correlation](03_events_and_correlation.md).
