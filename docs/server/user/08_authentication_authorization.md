# Chapter 08 — Authentication and Authorization

Once your server does something real, you need to control access. Two questions:

- **Authentication** ("authn"): *who is calling?*
- **Authorization** ("authz"): *is that caller allowed to do this?*

Because MCP is stateless (Chapter 01), both are decided **per request**. There is
no login that grants a lasting session; every request is judged on its own.

In this chapter we protect the notes server's `delete_note` so only callers with
the right permission may delete.

---

## 1. The gate every request passes through

```mermaid
flowchart TD
    Req["Incoming request"] --> Authn{"Authenticate<br/>who is this?"}
    Authn -->|denied| Reject401["Reject (401)"]
    Authn -->|"ok → principal"| Authz{"Authorize<br/>may they do this?"}
    Authz -->|denied| Reject403["Reject (403)"]
    Authz -->|ok| Handler["Your Tool / Resource / Prompt runs"]
```

Both checks run **before** your `execute()`/`read()`/`get()` code. If either
fails, your handler never runs and the client gets a rejection. This means your
tool code can assume the caller is already allowed.

---

## 2. Two ways to authenticate

`libCppMcp` gives you two layers, and you can use either or both:

1. **Custom callbacks** — you write a function that inspects the request and
   returns allow/deny. Best for simple or bespoke schemes.
2. **Built-in OAuth** — turn on JWT bearer-token validation and scope checks by
   setting `info.oauth` in `ServerCreateInfo`. Best for standard token-based HTTP
   deployments.

We focus on custom callbacks here because they show the mechanics clearly.

---

## 3. A custom authentication callback

Authentication receives an `AuthContext` (what the transport knows about the
request) and returns an `AuthenticationResult`.
`allow(principal, claims, granted_scopes)` accepts the caller and records who
they are; `deny(...)` rejects them. You supply the callback through
`ServerCreateInfo` (all auth is configured at construction):

```cpp
CppMcpServer::ServerCreateInfo info;
info.implementation.name = "notes-server";
info.implementation.version = "1.0.0";

info.authenticationCallback =
    [](const CppMcpServer::AuthContext &context) {
      // For HTTP, look at the Authorization header. (stdio has no headers.)
      auto it = context.headers.find("authorization");
      if (it != context.headers.end() && it->second == "Bearer alice-token") {
        std::string claims_jsonObj =
            R"({"tenant":"example-notes","accountType":"author"})";
        return CppMcpServer::AuthenticationResult::allow(
            "alice", claims_jsonObj, {"notes.read", "notes.write"});
      }
      // No/unknown token: reject before any handler runs.
      return CppMcpServer::AuthenticationResult::deny("Unknown or missing token");
    };
```

When you `allow("alice", ...)`, the library records `"alice"` as the trusted
**principal** for this request. It becomes available to your handlers as
`ctx.principal`. `claims` is one serialized JSON object for application-specific
identity data. `granted_scopes` is the explicit trusted permission list; keeping
it separate avoids treating an arbitrary claim as an authorization decision.
Construct `claims` with any JSON library or a validated JSON literal.

For the built-in HTTP transport, keys in `context.headers` are lowercase. Use
`context.headers.find("authorization")`, as in the example. Conflicting
duplicate `Authorization` or `Origin` headers are rejected before your callback
runs.

> **Security rule:** the principal is *server-decided*, never client-asserted.
> A client cannot put `"principal": "admin"` in its JSON params and be believed —
> the library ignores/overwrites any such value. Trust only what your auth
> callback returns.

---

## 4. A custom authorization callback

Authorization runs after authentication and decides whether *this authenticated
caller* may perform *this specific request*. It sees the `AuthContext`
(including the JSON-RPC method being called) and the authentication result. Set
it on the same `ServerCreateInfo`. This first example requires write permission
for every Tool call without parsing JSON:

```cpp
info.authorizationCallback =
    [](const CppMcpServer::AuthContext &context,
       const CppMcpServer::AuthenticationResult &authn) {
      if (context.json_rpc_method != "tools/call") {
        return CppMcpServer::AuthorizationResult::allow();
      }

      const bool can_write =
          std::find(authn.granted_scopes.begin(),
                    authn.granted_scopes.end(),
                    "notes.write") != authn.granted_scopes.end();
      if (can_write) {
        return CppMcpServer::AuthorizationResult::allow();
      }

      return CppMcpServer::AuthorizationResult::deny(
          "Need notes.write to call Tools");
    };

// ... fill in the rest of `info`, then:
CppMcpServer::MCPServer server(std::move(info));
```

```mermaid
sequenceDiagram
    participant Client
    participant Authn
    participant Authz
    participant Tool as delete_note
    Client->>Authn: tools/call delete_note (Bearer alice-token)
    Authn-->>Authz: allow, principal=alice, scope="notes.read notes.write"
    Authz->>Authz: method is delete_note → needs notes.write ✓
    Authz-->>Tool: allow
    Tool-->>Client: Deleted note-1
```

If Alice's token only had `notes.read`, the authorization step would deny the
Tool call with a 403, and the Tool's `execute()` would never run.

To inspect Tool names, arguments, or extension fields in a custom policy, parse
`context.payload_jsonval` with your application's JSON library.
`AuthContext` deliberately exposes the complete payload as an arbitrary JSON
value string, so using
`libCppMcp` does not force your callback to use `jsoncons`.

---

## 5. Using the principal for isolation

The authenticated principal is the right way to keep users' data separate. Recall
from Chapter 04 that `NoteResourceProvider::listResources` receives a
`principal_key`. A multi-user notes server would use it to show each caller only
their own notes:

```cpp
// Illustrative: store notes per principal and filter the listing.
for (const Note &note : store_->listOwnedBy(principal_key))
  out.push_back(std::make_shared<NoteResource>(store_, note));
```

The same principal flows into tasks and the rate limiter (next chapter), so one
user cannot see or exhaust another user's work.

> **Beginner mistake to avoid:** using a user id taken from JSON arguments for
> isolation. Always use `ctx.principal` / the `principal_key` the library gives
> you — that value is the one your auth callback vouched for.

---

## 6. Built-in OAuth (when you outgrow callbacks)

For a standard HTTP deployment, enable OAuth by setting `info.oauth`:

```cpp
CppMcpServer::OAuth::OAuthConfig config;
config.resource = "https://mcp.example.com/mcp";
config.authorization_servers = {"https://auth.example.com"};
config.issuers = {"https://auth.example.com"};
config.jwks_uri = "https://auth.example.com/.well-known/jwks.json";
config.allowed_algorithms = {"RS256"};
config.required_scopes = {"mcp.read"};
config.tool_scopes["delete_note"] = {"notes.write"};
info.oauth = config;  // enabled when present
```

This installs JWT bearer-token validation, serves the RFC 9728
protected-resource metadata document, and emits proper `WWW-Authenticate`
challenges on 401/403. Validated token principals feed the same isolation
machinery as custom callbacks. If you also set custom callbacks, they run *after*
the built-in OAuth gates for extra business rules.

### What "OAuth support" means here (resource server, not authorization server)

MCP's authorization model is built on OAuth 2.1, and it assigns the MCP server
the role of **OAuth 2.0/2.1 Resource Server (RS)**: it *validates* access tokens
and enforces scopes, but it does **not** issue them. That is exactly what this
library implements:

- **What it does (RS):** verifies JWT bearer tokens (signature, audience binding
  to `resource`, issuer allowlist, `alg` allowlist, JWKS with cache + bounded
  stale grace), enforces required/per-method/per-tool/per-resource/per-prompt
  scopes, and serves RFC 9728 protected-resource metadata so clients can
  discover your authorization server.
- **What it does not do (AS / client):** it is not an OAuth Authorization
  Server — there is no `/authorize` or `/token` endpoint, no token issuance, no
  PKCE, no Dynamic Client Registration (RFC 7591), and no RFC 8414 authorization
  server metadata. Token issuance is delegated to a separate authorization
  server you configure via `authorization_servers`. The C++ client
  (`MCPClient`) likewise does not perform the browser authorization-code flow;
  supply an already-issued bearer token.

This division is the MCP-specified design, not a limitation: an MCP server
should be a resource server, and issuing tokens from it would be incorrect.


The JWT's verified scopes remain authoritative for built-in OAuth
authorization. A custom authentication callback can add application claims,
but it cannot manufacture a missing OAuth scope or replace the library's
trusted scope snapshot—even when the token's verified scope set is empty.

The constructor validates security-sensitive configuration before the server
starts:

- `resource` is required for audience binding;
- `jwks_uri` must be HTTPS and hosted by a configured issuer/authorization
  server, unless its host is explicitly listed in `trusted_jwks_hosts`;
- duplicate static `kid` values are rejected;
- HS256/384/512 secrets must be at least 32/48/64 bytes;
- configure `allowed_algorithms` to the exact algorithms your deployment uses.

Remote JWKS parsing accepts only signature keys that permit `verify`, rejects
duplicate or empty `kid` values, validates RSA/EC key family and strength, and
uses expired cache entries only for the bounded
`jwks_stale_grace_seconds` interval.

stdio requests skip OAuth token validation (there is no HTTP layer to carry a
bearer token), so OAuth is an HTTP-deployment feature.

---

## 7. Where we are

Your server can now identify callers and control what each may do, keeping users
isolated. The last protective layer is throughput: in
[Chapter 09 — Rate Limiting](09_rate_limiting.md) we stop any one caller from
overwhelming the server.
