# Chapter 12 — A 3D Math Server

This sample is intentionally smaller than the notes server but demonstrates a
different combination of MCP features:

- fast Tools that return immediately;
- simple scalar Tools for a quick connection check;
- a Task-required Tool for larger matrix work;
- a binary JPEG Resource bundled with the executable;
- both stdio and Streamable HTTP transports.

The complete source is under
[`examples/math3d/server/`](../../../examples/math3d/server/).

---

## 1. What the server exposes

```mermaid
flowchart LR
    Client["MCP client"] --> Discover["server/discover"]
    Client --> Inline["Inline Tools"]
    Client --> Task["Task-required Tool"]
    Client --> Resource["JPEG Resource"]

    Inline --> Add["add_numbers"]
    Inline --> Multiply["multiply_numbers"]
    Inline --> M4["multiply_matrices_4x4"]
    Inline --> Vector["transform_vector"]
    Task --> Dense["matrix_multiply"]
    Resource --> Portrait["math3d://assets/praveen.jpeg"]
```

| Surface | Name | Purpose |
| --- | --- | --- |
| Tool | `add_numbers` | Add two scalar numbers inline. |
| Tool | `multiply_numbers` | Multiply two scalar numbers inline. |
| Tool | `multiply_matrices_4x4` | Multiply two common 4x4 transformation matrices inline. |
| Tool | `transform_vector` | Apply a 4x4 matrix to `[x, y, z, w]`. |
| Tool + Task | `matrix_multiply` | Multiply compatible dense matrices larger than 4x4. |
| Resource | `math3d://assets/praveen.jpeg` | Return the bundled JPEG as a base64 blob. |

---

## 2. Source layout: one Tool per file

Each MCP Tool has one matching public example header and one implementation
file. This keeps metadata, validation, and execution logic easy to find:

| Tool | Declaration | Implementation |
| --- | --- | --- |
| `add_numbers` | [`AddNumbersTool.h`](../../../examples/math3d/server/include/AddNumbersTool.h) | [`AddNumbersTool.cpp`](../../../examples/math3d/server/src/AddNumbersTool.cpp) |
| `multiply_numbers` | [`MultiplyNumbersTool.h`](../../../examples/math3d/server/include/MultiplyNumbersTool.h) | [`MultiplyNumbersTool.cpp`](../../../examples/math3d/server/src/MultiplyNumbersTool.cpp) |
| `multiply_matrices_4x4` | [`MultiplyMatrices4x4Tool.h`](../../../examples/math3d/server/include/MultiplyMatrices4x4Tool.h) | [`MultiplyMatrices4x4Tool.cpp`](../../../examples/math3d/server/src/MultiplyMatrices4x4Tool.cpp) |
| `transform_vector` | [`TransformVectorTool.h`](../../../examples/math3d/server/include/TransformVectorTool.h) | [`TransformVectorTool.cpp`](../../../examples/math3d/server/src/TransformVectorTool.cpp) |
| `matrix_multiply` | [`MultiplyLargeMatricesTool.h`](../../../examples/math3d/server/include/MultiplyLargeMatricesTool.h) | [`MultiplyLargeMatricesTool.cpp`](../../../examples/math3d/server/src/MultiplyLargeMatricesTool.cpp) |

The Tool files share only the math domain module:

- [`Math3D.h`](../../../examples/math3d/server/include/Math3D.h) and
  [`Math3D.cpp`](../../../examples/math3d/server/src/Math3D.cpp) own the matrix
  model, validation, and mathematical operations.

Each Tool `.cpp` contains its own input schema, output schema, argument parsing,
and result construction. This intentionally repeats a small amount of JSON so a
reader can understand one Tool without following a chain of helper calls.
Every Tool directly inherits `CppMcpServer::Tool`.

Registration remains explicit in
[`main.cpp`](../../../examples/math3d/server/src/main.cpp), so a reader can see
the complete server surface without opening an aggregate header.

---

## 3. Quick test with Inspector

The scalar Tools are the fastest way to confirm that discovery, Tool listing,
Tool input, and Tool output are all working.

Call `add_numbers` with:

```json
{
  "left": 7,
  "right": 5
}
```

The structured result is:

```json
{
  "result": 12
}
```

Call `multiply_numbers` with:

```json
{
  "left": 6,
  "right": 7
}
```

The structured result is:

```json
{
  "result": 42
}
```

Both Tools execute inline and do not require the Tasks extension.

---

## 4. Why there are two matrix multiplication Tools

Task support is part of immutable Tool metadata. A Tool advertises one of:

- no Task support;
- optional Task support;
- required Task support.

The server cannot truthfully advertise one Tool as inline for small inputs and
Task-required for large inputs. The sample therefore uses a clean split:

```mermaid
flowchart TD
    Need["Matrix multiplication"] --> Size{"Exactly 4x4?"}
    Size -->|yes| Inline["multiply_matrices_4x4<br/>inline result"]
    Size -->|no| Large["matrix_multiply<br/>Task required"]
    Large --> Created["CreateTaskResult"]
    Created --> Poll["tasks/get"]
    Poll --> Done["Completed CallToolResult"]
```

`matrix_multiply` sets:

```cpp
params.taskSupport = CppMcp::TaskSupport::Required;
```

A client must declare:

```cpp
info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
    std::string("{}");
```

Otherwise the server rejects that Tool call with
`MissingRequiredClientCapability`.

---

## 5. Defensive matrix parsing

The reusable math layer is in
[`Math3D.h`](../../../examples/math3d/server/include/Math3D.h) and
[`Math3D.cpp`](../../../examples/math3d/server/src/Math3D.cpp).

It checks:

- the top-level value is a non-empty array;
- every row is a non-empty array;
- all rows have the same number of columns;
- every value is numeric and finite;
- the matrix stays within the sample's element limits;
- `left.columns == right.rows`;
- output dimensions cannot overflow `std::size_t`.

These checks are still necessary even with an `inputSchema`. JSON Schema checks
the wire shape; application code checks mathematical relationships between
fields.

Tool-specific JSON stays in the Tool implementation rather than a shared
wrapper layer. For example, `AddNumbersTool.cpp` shows the schema, reads
`left` and `right`, performs the addition, and creates the result in one linear
flow.

---

## 6. The JPEG Resource

The source image is committed at:

```text
examples/math3d/server/mcpfolder/praveen.jpeg
```

CMake copies it beside the built executable:

```text
<binary-directory>/mcpfolder/praveen.jpeg
```

Installation keeps the same relative arrangement:

```text
<install-prefix>/bin/math3d_server
<install-prefix>/bin/mcpfolder/praveen.jpeg
```

`PortraitResource` reads the bytes and returns:

```json
{
  "blob": "<standard base64>"
}
```

The Resources handler adds the URI and `image/jpeg` MIME type to the canonical
ResourceContents item.

---

## 7. Build and run

Build all examples:

```bash
cmake -S . -B build/examples -DCPPMCP_BUILD_PROFILE=examples
cmake --build build/examples --target math3d_server --parallel
```

Run over stdio:

```bash
./build/examples/server_math3d/math3d_server --stdio
```

Run over HTTP:

```bash
./build/examples/server_math3d/math3d_server --http --port 8080
```

The packaged build places the server under:

```text
out/<platform>/<architecture>/release/bin/math3d_server
```

---

## 8. Test with the matching client

The matching client performs the complete workflow:

```bash
out/macos/arm64/release/bin/math3d_client \
  --stdio out/macos/arm64/release/bin/math3d_server --stdio
```

On success it prints one JSON summary:

```json
{
  "addNumbers": true,
  "largeMatrixDimension": 32,
  "multiply4x4": true,
  "multiplyNumbers": true,
  "portraitBytes": 13272,
  "resourceRead": true,
  "server": "math3d-server",
  "success": true,
  "taskCompleted": true,
  "taskCreated": true,
  "transformVector": true
}
```

The exact JPEG byte count is tested against the committed asset rather than
hard-coded into the Python integration test.

Next, read the matching
[3D Math Client chapter](../../client/user/13_3d_math_client.md).
Then continue this server guide with
[Chapter 13 — Optional Server Helpers](13_server_helpers.md).
