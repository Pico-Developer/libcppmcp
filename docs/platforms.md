# Platform Build Guide

`libCppMcp` supports Windows x64, Linux x64/arm64, macOS arm64/x64, and
Android/AOSP through the Android NDK.

Every build has the same protocol capabilities. POCO Streamable HTTP,
OAuth/JWKS networking, OpenSSL JWT validation, and HMAC/AES-GCM request-state
protection are mandatory. There are no HTTP-disabled or crypto-disabled
library variants.

## 1. Build interface

Run the complete Release and Debug matrix, examples/tests, package validation,
and Doxygen:

```bash
./build.sh
```

Select platforms or configurations:

```bash
./build.sh macos
./build.sh linux windows
./build.sh --release-only aosp
./build.sh --debug-only host
```

Select one build component:

```bash
./build.sh --component library
./build.sh --component examples --release-only host
./build.sh --component docs
```

| Component | Result |
| --- | --- |
| `all` | Library, fixtures/tests, examples, packages, and Doxygen. Default. |
| `library` | CppMcp library/package only, including package-consumer validation. |
| `examples` | All portable examples plus their CppMcp library dependency; bash-shell server on supported desktop POSIX. |
| `docs` | Public and contributor Doxygen only; platform/config selectors are rejected. |

For `all`, `library`, and `examples`, clang-format and clang-tidy use the same
component boundary. In particular, `--component examples` checks the library
and examples but does not analyze test translation units.

Outputs are isolated:

```text
out/macos/<arm64|x64>/<release|debug>/
out/linux/<arm64|x64>/<release|debug>/
out/windows/x64/<release|debug>/
out/aosp/<abi>/<release|debug>/
```

Missing build tools are offered for installation. For unattended runs:

```bash
./build.sh --install-missing
```

Disable prompts and fail instead:

```bash
./build.sh --no-install-missing linux
```

Inspect target selection without downloads or builds:

```bash
./build.sh --dry-run
```

## 2. Mandatory dependencies

Native desktop builds use package-manager POCO and OpenSSL installations.
Cross builds create target-specific static dependency packages:

- OpenSSL 3.5.7;
- POCO 1.15.2, limited to Foundation, Util, Net, Crypto, NetSSL, and JSON;
- each source archive is SHA-256 verified before extraction;
- completed target packages are cached under `build/dependencies`;
- the dependency package is merged into the matching `out/` prefix so a clean
  downstream `find_package(CppMcp)` consumer has everything it needs;
- license texts are copied under
  `share/licenses/CppMcp/third_party`.

Cross dependency builds require CMake, Ninja, Python 3.10+, Perl, and GNU Make.
`build.sh` offers to install them when supported. Set
`CPPMCP_DEPENDENCY_CACHE_DIR` to move the cache, or
`CPPMCP_DEPENDENCY_PREFIX` to use a prebuilt target dependency prefix. A
custom prefix must contain compatible static OpenSSL and POCO CMake packages.

`cmake/CppMcpDependencies.cmake` is the canonical version/checksum manifest for
jsoncons, OpenSSL, POCO, Zig, Android command-line tools, and the Android NDK.
Automatic installers use pinned archive names and published checksums rather
than resolving a moving "latest" tool release at runtime.

Cross-target POCO builds include the JSON component because POCO Util's static
package metadata references it when enabled and because the Math3D client is
the compiled demonstration that applications may choose a JSON library other
than CppMcp's private jsoncons implementation. CppMcp's exported target still
does not link `Poco::JSON`; the Math3D example declares that direct dependency.

Automatic discovery also enforces the manifest versions for Zig and the
Android NDK. Set `ZIG` to an explicit executable or
`CPPMCP_ANDROID_NDK_VERSION` to an explicit revision when intentionally testing
a different toolchain; otherwise a mismatched system tool is ignored and the
normal install/fail policy applies.

## 3. macOS

Install native development dependencies:

```bash
brew install cmake ninja poco openssl@3 llvm zig perl make doxygen
python3 -m pip install pytest
```

Build either architecture:

```bash
CPPMCP_MACOS_ARCH=arm64 ./build.sh macos
CPPMCP_MACOS_ARCH=x64 ./build.sh macos
```

A matching macOS target uses AppleClang plus Homebrew POCO/OpenSSL. The opposite
macOS architecture gets target-built static dependencies. Non-macOS hosts use
Zig for the target compiler.

Direct native CMake:

```bash
cmake -S . -B build/macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCPPMCP_BUILD_PROFILE=all
cmake --build build/macos --parallel
```

## 4. Linux

Ubuntu/Debian native dependencies:

```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake libpoco-dev libssl-dev make ninja-build perl \
  python3 python3-pytest clang-format clang-tidy clang-tools doxygen
```

Build either architecture:

```bash
CPPMCP_LINUX_ARCH=x64 ./build.sh linux
CPPMCP_LINUX_ARCH=arm64 ./build.sh linux
```

A matching Linux target uses the system compiler and system POCO/OpenSSL.
Cross-architecture or non-Linux builds use Zig and the pinned static dependency
builder.

Direct native CMake:

```bash
cmake -S . -B build/linux \
  -DCMAKE_BUILD_TYPE=Release \
  -DCPPMCP_BUILD_PROFILE=all
cmake --build build/linux --parallel
```

## 5. Windows

Cross-build Windows x64 from macOS, Linux, or Git Bash:

```bash
./build.sh windows
```

The build uses Zig's MinGW target and builds static OpenSSL/POCO for Windows.
The bash reference server is omitted because it requires a POSIX shell. The
library, test fixtures, schema validator, notes/console examples, both 3D math
executables, and the bundled JPEG are packaged for Windows.

On Windows, `build.sh` can use `winget` to offer CMake, Ninja, Zig, Python,
Strawberry Perl, and GNU Make. The static POCO build uses the repository's
deterministic `poco_message_compiler.py` for its Foundation message header, so
the Windows SDK message compiler is not required.

For a native MSVC package, use Visual Studio and the repository `vcpkg.json`:

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\src\vcpkg
C:\src\vcpkg\bootstrap-vcpkg.bat

cmake -S . -B build\windows `
  -A x64 `
  -DCMAKE_TOOLCHAIN_FILE=C:\src\vcpkg\scripts\buildsystems\vcpkg.cmake `
  -DCPPMCP_BUILD_PROFILE=all
cmake --build build\windows --config Release --parallel
```

## 6. Android / AOSP

Set an NDK and build:

```bash
export ANDROID_NDK_HOME="$ANDROID_HOME/ndk/28.2.13676358"
export ANDROID_ABI=arm64-v8a
export ANDROID_PLATFORM=android-24
./build.sh aosp
```

The dependency builder compiles OpenSSL and the minimal POCO modules with the
same Android toolchain and merges them into the AOSP package. HTTP, OAuth,
JWT, and request-state cryptography are therefore present just as on desktop.

Other ABIs:

```bash
ANDROID_ABI=x86_64 ./build.sh --release-only aosp
ANDROID_ABI=armeabi-v7a ANDROID_PLATFORM=android-24 ./build.sh aosp
```

Cross-built executables cannot run on the host. The build compile-links a clean
downstream package consumer without executing it. Product integration should
add on-device transport and lifecycle tests.

## 7. Custom transports

If the platform environment does not allow child processes or TCP, select
`CppMcp::TransportKind::Custom` and provide an application-owned transport.
The built-in HTTP implementation remains available; a custom transport is an
application architecture choice, not a reduced library profile.

## 8. Verification

CI and local release checks cover:

- Google-style formatting and parallel clang-tidy;
- native Linux/macOS full builds and functional tests;
- Windows MSVC/vcpkg and Zig cross packages;
- a Linux arm64 cross package with bundled POCO/OpenSSL;
- AOSP arm64-v8a with bundled POCO/OpenSSL;
- downstream package consumption;
- the MCP 2026-07-28 schema-backed pytest suite.

Run locally:

```bash
./build.sh
./test.sh --mode automated
```
