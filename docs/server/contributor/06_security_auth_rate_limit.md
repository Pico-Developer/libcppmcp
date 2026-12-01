# Security, OAuth, Authorization, Origin Policy, and Rate Limiting Internals

## Beginner orientation — MCP, the spec, and security internals

MCP servers may expose actions and data that require protection. The 2026-07-28
stateless spec means authentication and authorization must be evaluated per
request; discovery does not create a trusted session. `libCppMcp` implements
custom callbacks, OAuth/JWT validation for HTTP, principal propagation, Origin
checks, and token-bucket rate limiting.

- **Why this document matters:** security code decides who can call methods, who
  owns tasks/resources, and which expensive operations are admitted.
- **What this document covers:** auth callbacks, `AuthHelper`, OAuth metadata,
  JWT/JWKS, scopes, principal stamping, Origin policy, and `RateLimiter`.
- **How to use it:** use it before changing auth behavior, principal handling,
  OAuth config, JWT validation, Origin checks, or rate-limit logic.

This tutorial explains the security-related internals of the server library:
custom auth callbacks, OAuth protected-resource support, JWT validation, JWKS
caching, principal propagation, authorization scopes, Origin checks, and rate
limiting.

Security code is intentionally split across transports, `AuthHelper`, OAuth
helpers, validators, and `RateLimiter`. This document explains where each
responsibility belongs.

---

## Chapter 1 — Security boundaries

Security decisions happen before method handlers do expensive or sensitive work.

Layers:

1. `PocoTransport` validates Origin and HTTP request shape.
2. Transport builds `AuthContext`.
3. Transport calls authentication callback.
4. Transport stamps trusted principal.
5. Transport preflights JSON-RPC shape.
6. Transport calls authorization callback.
7. Transport applies rate-limit admission.
8. `MCPServer` and handlers use `RequestContext::principal` for isolation.

The client never gets to assert its own trusted principal.

```mermaid
flowchart TD
    REQ[Inbound request] --> ORIGIN[Origin / HTTP shape checks]
    ORIGIN --> AUTHN[Authentication]
    AUTHN --> STAMP[Stamp trusted principal]
    STAMP --> PREFLIGHT[JSON-RPC preflight]
    PREFLIGHT --> AUTHZ[Authorization]
    AUTHZ --> LIMIT[Rate limiting]
    LIMIT --> DISPATCH[MCPServer dispatch]
    DISPATCH --> HANDLER[Handler / object code]
```

---

## Chapter 2 — Custom auth callbacks

Embedders can configure:

- custom authentication callback;
- custom authorization callback.

The callbacks receive `AuthContext`, which includes transport name, HTTP data
when present, body size, neutral serialized payload, typed JSON-RPC id,
JSON-RPC method, notification flag, and neutral transport metadata. The
built-in HTTP transport stores header names in lowercase and rejects conflicting
duplicate `Origin` and `Authorization` headers before callbacks run.

Without OAuth, callbacks provide the full policy. With OAuth enabled, built-in
OAuth checks run first, and custom callbacks run afterward for extra business
rules. `AuthenticationResult::claims` is a serialized object string;
`AuthorizationResult::data` is an optional arbitrary JSON string.

When OAuth is enabled, the JWT validator's verified scope snapshot is
authoritative for built-in scope authorization. A custom authentication
callback may add application claims, but its `granted_scopes` value cannot
replace the verified snapshot or grant permissions absent from the validated
token. This remains true when the verified token contains no scopes.

Contributor rule: keep callback invocation at the transport/admission boundary.
Do not call user auth callbacks from deep inside handlers.

For an id-bearing Streamable HTTP request, an authentication or authorization
denial uses both protocol layers:

- HTTP `401` or `403` (plus `WWW-Authenticate` when supplied) communicates the
  OAuth/auth policy outcome;
- a JSON-RPC server-error body with the original request id preserves request
  correlation and the application-facing denial message.

Callback-provided `WWW-Authenticate` values are validated again at the final
HTTP boundary. Values containing control characters are omitted, and callback
messages are never copied into the HTTP reason phrase.

Notifications have no request id, so their auth denials remain status-only.

---

## Chapter 3 — `AuthHelper`

`AuthHelper` coordinates built-in OAuth and custom callback composition.

It owns:

- auth mode;
- OAuth config;
- JWT validator;
- protected-resource metadata generation;
- custom authentication and authorization callbacks.

Setting `ServerCreateInfo::oauth` configures `AuthHelper` and installs callbacks
on the selected transport during construction. HTTP requests then receive OAuth
validation before dispatch. Stdio skips bearer-token OAuth validation but can
still use custom callbacks (`ServerCreateInfo::authenticationCallback` /
`authorizationCallback`).

`AuthHelper` validates OAuth configuration before publishing it:

- `resource` is required so JWT audience checks cannot be skipped;
- duplicate static key ids and empty keys are rejected;
- HMAC keys must meet their JOSE algorithm's minimum length;
- `jwks_uri` must be HTTPS;
- its host must match an issuer/authorization-server host or appear explicitly
  in `trusted_jwks_hosts`.

This makes configuration errors constructor failures instead of delayed
authentication outages.

---

## Chapter 4 — OAuth protected-resource metadata

Scope of "OAuth" here: the server is an OAuth 2.0/2.1 **resource server**. It
validates bearer tokens and enforces scopes; it never issues them. There is no
authorization-server surface (`/authorize`, `/token`, PKCE, RFC 7591 dynamic
client registration, RFC 8414 AS metadata) and no client-side authorization-code
flow. Token issuance is delegated to the external `authorization_servers`. Keep
new auth code on the validation side of this boundary.

When OAuth is enabled, the server builds RFC 9728 protected-resource metadata
from `OAuthConfig` and passes it to the transport.

`PocoTransport` serves it unauthenticated at:

- `/.well-known/oauth-protected-resource`
- the path-specific RFC 9728 form derived from the configured resource, such as
  `/.well-known/oauth-protected-resource/public/mcp`

Query components on the resource identifier are excluded from the metadata
document URL.

This route is a transport concern because it is HTTP-specific and not a JSON-RPC
method.

If metadata generation changes, update both auth docs and HTTP tests.

---

## Chapter 5 — JWT validation

`JwtValidator` validates bearer JWTs. It checks configured issuer/audience/key
material and extracts claims/scopes.

`JwksCache` resolves keys from configured JWKS sources and caches them.

Contributor rules:

- keep token parsing errors distinct from authorization failures;
- never log raw tokens, request parameters, response bodies, resource content,
  tool output, request-state values, or application exception text;
- return stable generic Internal-error messages to clients instead of
  forwarding `std::exception::what()`;
- preserve RFC 6750-style `WWW-Authenticate` challenges;
- test expired/invalid issuer/invalid audience/missing scope cases;
- configure `allowed_algorithms` and reject `alg: none`;
- enforce algorithm/key-family agreement: HS uses symmetric secrets, RS uses
  RSA keys of at least 2048 bits, and ES uses the matching curve/signature size;
- reject unsupported critical JWT headers and malformed NumericDate claims;
- remote JWKS keys must be signature keys and permit `verify`;
- reject empty or duplicate remote `kid` values instead of choosing one;
- serve an expired cache after refresh failure only within
  `jwks_stale_grace_seconds`, then fail closed;
- keep cache behavior deterministic in tests where possible.

For HMAC deployments, pin `OAuthKeyType::Symmetric` and use at least 32, 48, or
64 bytes for HS256, HS384, or HS512. For asymmetric deployments, prefer a
single allowed algorithm family that matches the issuer's published keys.

---

## Chapter 6 — Scope authorization

OAuth scope checks are derived from `OAuthConfig`:

- global required scopes;
- method-level scopes;
- per-tool scopes;
- per-resource scopes;
- per-prompt scopes;
- parameter-based generic rules where configured.

`AuthHelper` computes required scopes for the current JSON-RPC request and
compares them with `AuthenticationResult::granted_scopes`.

With built-in OAuth, that vector is populated only from the JWT validator's
verified `scope`/`scp` claims and remains authoritative after custom
authentication runs. Without built-in HTTP OAuth, a custom callback may supply
`granted_scopes` directly. Application-defined claims remain available as the
neutral serialized `claims` object, but are not implicitly promoted to trusted
permissions.

Scope failure should return a 403-style challenge for HTTP when OAuth is the
policy source. Custom authorization failures without a challenge can return
JSON-RPC server errors for request/response calls.

---

## Chapter 7 — Principal propagation

After authentication, the transport stamps `authentication.principal` into
internal `_meta`. `MCPServer` parses it into `RequestContext::principal`, and
handlers build `InputContext::principal` for Tools/Resources/Prompts.

Consumers:

- dynamic resources and providers;
- completion providers;
- task owner isolation;
- task notification routing;
- principal-scoped rate-limit buckets;
- application code that needs caller identity.

Never use a client-provided `principal`, `owner`, or user field from ordinary
params as the security identity.

---

## Chapter 8 — Origin policy

`OriginPolicy` protects local Streamable HTTP deployments from browser-origin
abuse. `PocoTransport` checks the `Origin` header before reading/dispatching the
request.

Origin policy is not authentication. It is a local deployment hardening layer.
Remote or production servers still need real authn/authz.

If changing Origin behavior, test:

- absent Origin;
- allowed localhost origins;
- disallowed external origins;
- preflight behavior.

---

## Chapter 9 — Rate limiter architecture

`RateLimiter` is server-owned and transport-admitted. It uses token buckets.

Configuration contains:

- enabled flag;
- scope (`Principal`, `Method`, `Global`);
- default rule;
- method rules;
- object rules.

`object_rules` is a nested map: `object_rules[method][objectKey]`. Callers
normally use `setObjectRule()` instead of mutating it directly. Replacing the
complete config also clears accumulated bucket state so an old policy's token
history cannot leak into the new policy.

Rule resolution order:

1. object rule;
2. method rule;
3. default rule.

Denied requests with ids receive JSON-RPC server errors with `retryAfterMs`.
Denied notifications are dropped/accepted with no JSON-RPC response.

```mermaid
flowchart LR
    REQ[RateLimitRequest] --> OBJ{Object rule?}
    OBJ -->|yes| OBJB[Object bucket]
    OBJ -->|no| METHOD{Method rule?}
    METHOD -->|yes| METHODB[Method bucket]
    METHOD -->|no| DEFAULT[Default bucket]
    OBJB --> DECISION[Allow or deny]
    METHODB --> DECISION
    DEFAULT --> DECISION
```

---

## Chapter 10 — Rate-limit object keys

Private transport admission derives object-specific keys from parsed request
params before calling the typed `RateLimiter`:

- `tools/call`: `params.name`;
- `prompts/get`: `params.name`;
- `resources/read`: `params.uri`;
- `completion/complete`: completion ref key.

Handlers register object rules when objects with `RateLimitRule`s are
registered. They remove rules when objects are unregistered. The public
`RateLimiter` receives a normalized `RateLimitRequest`; parsed JSON extraction
and JSON-RPC denial construction stay private to the transport layer.

Keep extraction logic, registration logic, and tests aligned.

---

## Chapter 11 — Security test checklist

Security changes should test:

- unauthenticated allow path when no policy is configured;
- custom auth denial;
- custom authz denial;
- OAuth metadata route;
- missing bearer token;
- invalid JWT;
- missing required scope;
- method-specific scope;
- object-specific scope;
- principal isolation for tasks/resources;
- Origin rejection;
- rate-limit denial and retry data;
- notifications with no JSON-RPC id.

Security regressions are often cross-layer, so run both auth-focused tests and
full spec coverage after changes.
