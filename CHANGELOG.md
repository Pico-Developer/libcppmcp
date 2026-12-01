# Changelog

All notable changes to `libCppMcp` are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-08-19

First public release, targeting the MCP **2026-07-28** stateless protocol. This
is the baseline version; the public API is under SemVer from here, so future
breaking changes require a major version bump.

- C++17 static library (`libCppMcp`) for building MCP servers and asynchronous
  MCP clients on Windows, Linux, macOS, and AOSP.
- Server framework: Tools, Resources, Resource Providers, RFC 6570 Resource
  Templates, Prompts, Completion, Tasks, MRTR, notifications, and subscriptions.
- OAuth 2.0/2.1 **resource server** support: JWT/JWKS bearer-token validation
  and scope enforcement with RFC 9728 protected-resource metadata, plus custom
  authentication/authorization callbacks and server-owned rate limiting. Token
  issuance is delegated to an external authorization server.
- Non-blocking client framework delivering responses, notifications, failures,
  and MRTR input requests through a single event callback, with optional typed
  event-data helpers.
- Built-in stdio and Streamable HTTP transports plus custom transports on both
  sides; JSON-library-neutral public headers (open JSON carried as
  `std::string`).
- Exported CMake package (`find_package(CppMcp CONFIG)`), guided user and
  contributor documentation, generated Doxygen references, reference example
  servers/clients, and a schema-backed protocol test suite validated against
  the authoritative MCP specification.
