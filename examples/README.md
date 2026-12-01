# Examples

All first-party sample applications live under this directory, grouped by
project. Each project has a `server/` and/or `client/` subdirectory.

```text
examples/
├── hello/            # smallest pair: one Tool over stdio
│   ├── server/       #   returns "Hello " + name
│   └── client/       #   launches the server, calls the Tool
├── hello_universe/   # same idea over Streamable HTTP, using the helpers
│   ├── server/
│   └── client/
├── math3d/           # 3D math, Tasks, and a JPEG Resource
│   ├── server/
│   └── client/       #   verifies the server asynchronously
├── bash_shell/
│   └── server/       # broad reference server
├── notes/
│   └── server/       # guided server tutorial
└── console/
    └── client/       # guided client tutorial
```

Build the library and every example with the canonical examples profile:

```bash
cmake -S . -B build/examples -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/examples --parallel
```

The normal platform build uses the `all` profile and installs the example
executables under `out/<platform>/<architecture>/release/bin`.

## Hello World pair

The smallest end-to-end sample. The server exposes one Tool, `say_hello`, that
returns `"Hello " + name`. The client launches the server over stdio, calls the
Tool with `"World"`, prints the reply, and exits. Both link only `CppMcp` (no
application JSON library).

```bash
out/macos/arm64/release/bin/hello_client \
  out/macos/arm64/release/bin/hello_server
# prints: Hello World
```

## Hello Universe pair

The same idea over **Streamable HTTP**, and using the library helpers instead of
raw JSON. The server builds its input schema with `ToolHelper` and reads the
argument with `JsonHelper`; the client confirms the connection with
`DiscoveryEventHelper` and reads the reply with `ToolsEventHelper`. Both link
only `CppMcp`.

Because HTTP clients connect to an already-running server, start the server
first, then run the client against its `/mcp` endpoint:

```bash
out/macos/arm64/release/bin/hello_universe_server --port 8080 &
out/macos/arm64/release/bin/hello_universe_client http://127.0.0.1:8080/mcp
# prints: Connected to hello-universe-server
#         Hello Universe World
```

## 3D math pair

Run the packaged client and let it start the server over stdio:

```bash
out/macos/arm64/release/bin/math3d_client \
  --stdio out/macos/arm64/release/bin/math3d_server --stdio
```

The client verifies:

- discovery and capability metadata;
- scalar addition and multiplication for a quick Tool smoke test;
- inline 4x4 matrix multiplication;
- homogeneous-vector transformation;
- task-backed 32x32 matrix multiplication;
- listing, reading, and decoding
  `math3d://assets/praveen.jpeg`.

The server example keeps every Tool in its own matching header/source pair.
Only the matrix model, validation, and arithmetic are shared in `Math3D`.
Each Tool implementation directly contains its schema, argument parsing, and
result construction so readers do not have to follow helper-on-helper calls.
See the server chapter's
[source-layout section](../docs/server/user/12_3d_math_server.md#2-source-layout-one-tool-per-file)
for the complete map.

See the guided
[server chapter](../docs/server/user/12_3d_math_server.md) and
[client chapter](../docs/client/user/13_3d_math_client.md).
