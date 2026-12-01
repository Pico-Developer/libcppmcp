# Security Policy

## Supported versions

`libCppMcp` follows SemVer. Only the latest `main` (currently version 1.0.0,
targeting the MCP **2026-07-28** protocol) receives security fixes. Older
commits and tags are not patched.

## Reporting a vulnerability

Please report suspected vulnerabilities **privately** so a fix can ship before
public disclosure. Do not open a public issue, pull request, or discussion for
a security problem, and do not include real credentials, tokens, or working
exploit payloads in any public location.

- Use GitHub's **"Report a vulnerability"** flow (Security tab -> Report a
  vulnerability) to open a private advisory, or
- contact the main contributor listed in [CONTRIBUTOR](CONTRIBUTOR).

Please include:

- affected version or commit;
- the component (transport, OAuth/JWT, MRTR state protection, rate limiter,
  schema validation, an example server, etc.);
- a minimal reproduction and the impact you observed;
- any relevant platform details (OS, compiler, transport).

You can expect an acknowledgement within a few business days. Once a fix is
available we will coordinate a disclosure timeline with you and credit the
report unless you prefer to remain anonymous.

## Scope and hardening notes

This library has a real security surface. When assessing a report, keep the
documented security model in mind:

- **Transport.** Streamable HTTP validates `Origin` for local-deployment
  hardening and enforces SEP-2243 routing-header/JSON-body consistency.
  Production deployments still require an explicit authorization policy.
- **OAuth / JWT / JWKS.** JWT validation enforces mandatory audience binding,
  an algorithm allowlist, key-type pinning, issuer-host-pinned JWKS URLs,
  duplicate-key rejection, and a bounded stale-key grace period. Authorization
  uses the JWT-verified internal scope snapshot; custom authentication-callback
  claims cannot add missing OAuth permissions.
- **MRTR request state.** Raw `requestState` is client-carried untrusted data.
  The HMAC-SHA-256 and AES-256-GCM helpers bind protected state to protocol,
  method, principal, expiry, and request digest. These bindings limit replay
  context and time but do **not** make a token single-use; add server-side
  consumption tracking when an operation must be single-use.
- **Tool inputs.** Tool implementations should validate arguments, enforce
  object-level access control, and sanitize outputs before returning content.
- **Reference servers.** The bash example executes raw shell commands and must
  never be exposed to untrusted clients or networks. Without authentication,
  local/example deployments share an anonymous owner and command effects are
  those of the host user running the server.
- **Secrets.** Keep secrets out of logs, `_meta`, Tool results, generated
  documentation, and committed fixture data.

Findings that depend on deploying an example server against untrusted input
without the documented hardening are considered configuration issues rather
than library vulnerabilities, but we still welcome reports that improve the
defaults or the documentation.
