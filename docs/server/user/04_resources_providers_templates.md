# Chapter 04 — Resources, Providers, and Templates

A **Resource** is read-only data the model can fetch by a **URI** (a unique
address like `note://note-1`). Where Tools *do* things, Resources *expose*
things. In this chapter we let the model read our notes back.

You will meet three related pieces:

- a **Resource** — one readable item;
- a **ResourceProvider** — supplies resources that change at runtime;
- a **ResourceTemplate** — advertises the URI *shape* so clients can build one.

---

## 1. Tool or Resource? A decision you will make often

```mermaid
flowchart TD
    Q{"Does the model need to<br/>change something,<br/>or just read something?"}
    Q -->|change| T["Tool<br/>(Chapter 03)"]
    Q -->|read| R{"Is the data at a stable address?"}
    R -->|yes, by URI| Res["Resource"]
    R -->|"computed from typed args"| P["Tool that returns data,<br/>or a Resource Template"]
```

Notes fit Resources perfectly: each note has a natural address, `note://<id>`,
and reading one changes nothing.

---

## 2. How a resource read flows

```mermaid
sequenceDiagram
    participant Client
    participant Server as MCPServer
    participant Provider as NoteResourceProvider
    participant Res as NoteResource
    participant Store as NoteStore

    Client->>Server: resources/list
    Server->>Provider: listResources(principal)
    Provider->>Store: list()
    Store-->>Provider: [note-1, note-2]
    Provider-->>Server: [NoteResource, NoteResource]
    Server-->>Client: [ note://note-1, note://note-2 ]

    Client->>Server: resources/read note://note-1
    Server->>Provider: getResource(principal, "note://note-1")
    Provider->>Res: read(ctx)
    Res->>Store: get("note-1")
    Store-->>Res: {title, body}
    Res-->>Client: text contents
```

---

## 3. A single note as a Resource

Because our notes come and go at runtime, each `NoteResource` is created on the
fly from a `Note`. Like tools, resources are **immutable** — configured once via
`Resource::Params` (full files:
[`include/NoteResources.h`](../../../examples/notes/server/include/NoteResources.h),
[`src/NoteResources.cpp`](../../../examples/notes/server/src/NoteResources.cpp)).

```cpp
CppMcpServer::Resource::Params NoteResource::makeParams(const Note &note) {
  CppMcpServer::Resource::Params params;
  params.uri = "note://" + note.id;                        // the address
  params.name = note.title.empty() ? note.id : note.title; // display name
  params.description = "Note " + note.id;
  params.mimeType = "text/plain";
  return params;
}

NoteResource::NoteResource(std::shared_ptr<NoteStore> store, const Note &note)
    : CppMcpServer::Resource(makeParams(note))
    , store_(std::move(store))
    , id_(note.id) {}
```

The `uri` **is** the resource's identity — it is how the client asks for this
exact note. `mimeType` tells the client how to interpret the bytes; `text/plain`
here.

The `read()` method returns the current contents. We read from the store *at read
time* so the client always sees the latest body:

```cpp
#include "server/helper/ResourceHelper.h"

std::variant<CppMcp::ReadResourceResult, CppMcp::InputRequiredResult>
NoteResource::read(const CppMcp::InputContext &ctx) {
  (void)ctx;

  const std::optional<Note> note = store_->get(id_);
  if (!note.has_value()) {
    return CppMcpServer::ResourceHelper::textResult(
        getUri(), "(note was deleted)", getMimeType(),
        CppMcp::CacheScope::Public);
  }
  return CppMcpServer::ResourceHelper::textResult(
      getUri(), note->title + "\n\n" + note->body, getMimeType(),
      CppMcp::CacheScope::Public);
}
```

The callback returns the complete MCP result. `contents` uses typed text/blob
variants, and `ttlMs`/`cacheScope` are explicit because the 2026-07-28 schema
requires both cache hints. `ResourceHelper::blobResult(...)` builds the common
one-blob form; the blob still must use canonical standard Base64. The helper
validates Resource URIs and blob encoding immediately. A zero `ttlMs` remains
present on the wire and means immediately stale.

---

## 4. Static vs dynamic: why we need a Provider

If your resources are fixed and known at startup, you can register each one
directly by passing a `Resource` to `registerObject(...)`. But our notes are
created and deleted while the server runs, so a fixed list will not work.

A **ResourceProvider** solves this. It is asked, *per request*, two questions:

- `listResources()` — "what resources exist right now?"
- `getResource(uri)` — "give me the resource at this URI."

```cpp
class NoteResourceProvider final : public CppMcpServer::ResourceProvider {
public:
  explicit NoteResourceProvider(std::shared_ptr<NoteStore> store);

  std::vector<std::shared_ptr<CppMcpServer::Resource>> listResources(
      const std::string &principal_key) override;

  std::shared_ptr<CppMcpServer::Resource> getResource(
      const std::string &principal_key,
      const std::string &uri) override;

private:
  static CppMcpServer::ResourceProvider::Params makeParams();
  std::shared_ptr<NoteStore> store_;
};
```

Like every registered server object, a provider receives all immutable metadata
through its constructor:

```cpp
CppMcpServer::ResourceProvider::Params NoteResourceProvider::makeParams() {
  CppMcpServer::ResourceProvider::Params params;
  params.name = "notes";
  params.description = "Provides notes that currently exist in the note store.";
  return params;
}

NoteResourceProvider::NoteResourceProvider(std::shared_ptr<NoteStore> store)
    : CppMcpServer::ResourceProvider(makeParams()),
      store_(std::move(store)) {}
```

`listResources` turns every stored note into a `NoteResource`:

```cpp
std::vector<std::shared_ptr<CppMcpServer::Resource>>
NoteResourceProvider::listResources(const std::string &principal_key) {
  (void)principal_key;
  std::vector<std::shared_ptr<CppMcpServer::Resource>> out;
  for (const Note &note : store_->list())
    out.push_back(std::make_shared<NoteResource>(store_, note));
  return out;
}
```

`getResource` parses the id out of the URI and builds one resource:

```cpp
std::shared_ptr<CppMcpServer::Resource> NoteResourceProvider::getResource(
    const std::string &principal_key,
    const std::string &uri) {
  (void)principal_key;
  const std::string prefix = "note://";
  if (uri.rfind(prefix, 0) != 0)
    return nullptr;                       // not one of ours
  const std::string id = uri.substr(prefix.size());
  const std::optional<Note> note = store_->get(id);
  if (!note.has_value())
    return nullptr;                       // no such note
  return std::make_shared<NoteResource>(store_, *note);
}
```

Returning `nullptr` simply means "I don't have that one" — the server turns it
into the right response for the client.

That `principal_key` argument is the authenticated user (empty when there is no
auth). You could use it to show each user only *their* notes. We ignore it here
and revisit it in [Chapter 08](08_authentication_authorization.md).

---

## 5. Resource Templates: advertising the URI shape

How does a client know that `note://<id>` is even a valid address to build? A
**ResourceTemplate** advertises the *pattern*. It is pure metadata — it holds no
data itself.

```cpp
CppMcpServer::ResourceTemplate::Params NoteResourceTemplate::makeParams() {
  CppMcpServer::ResourceTemplate::Params params;
  params.uriTemplate = "note://{id}";     // {id} is a fill-in-the-blank
  params.name = "note";
  params.description = "A note addressed by its id.";
  params.mimeType = "text/plain";
  return params;
}
```

The `{id}` is a placeholder the **client** fills in. `ResourceTemplate` is
metadata only: the server advertises the RFC 6570 pattern through
`resources/templates/list`, and the client expands it before calling
`resources/read` with a concrete URI such as `note://note-1`.

```mermaid
sequenceDiagram
    participant Client
    participant Server
    Client->>Server: resources/templates/list
    Server-->>Client: uriTemplate = note://{id}
    Client->>Client: expand id=note-1
    Client->>Server: resources/read uri=note://note-1
```

There is deliberately no server-side `expandUri()` callback. Requiring every
template subclass to implement an unused expansion function would duplicate
client RFC 6570 logic and create an API obligation that MCP does not define.

`uriTemplate` follows RFC 6570. The library validates the syntax at
registration, so malformed expressions such as `{}` or `{id:0}` are rejected.
Both `name` and `uriTemplate` are required by the MCP ResourceTemplate schema.

---

## 6. Registering the resource pieces

```cpp
server.registerObject(
    std::make_shared<NotesServerExample::NoteResourceProvider>(store));
server.registerObject(
    std::make_shared<NotesServerExample::NoteResourceTemplate>());
```

The library advertises `capabilities.resources` only when a Resource,
ResourceProvider, or ResourceTemplate is registered. After the two registrations
above, `resources/list` can return notes, `resources/templates/list` advertises
the URI pattern, and `resources/read` can fetch concrete note URIs.

---

## 7. Try it

After adding a note (Chapter 03), list resources:

```json
{ "jsonrpc": "2.0", "id": "3", "method": "resources/list",
  "params": { "_meta": { "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientInfo": { "name": "demo", "version": "1" },
    "io.modelcontextprotocol/clientCapabilities": {} } } }
```

Reply:

```json
{ "jsonrpc": "2.0", "id": "3", "result": {
  "resultType": "complete",
  "resources": [
    { "uri": "note://note-1", "name": "Groceries", "description": "Note note-1", "mimeType": "text/plain" }
  ],
  "ttlMs": 0,
  "cacheScope": "private"
} }
```

Then read one with `resources/read` and `{ "uri": "note://note-1" }`; the reply's
`contents` array holds the note text.

> **Beginner mistake to avoid:** using a URI that changes over time (like an
> index number that shifts when items are deleted). A resource URI should be a
> stable name for the *same* item, which is why we key on the note id, not its
> position in the list.

---

## 8. Where we are

The model can now create, delete, and read notes. Next, in
[Chapter 05 — Prompts and Completion](05_prompts_and_completion.md), we give the
user a reusable "summarize my notes" prompt and suggest values for its options.
