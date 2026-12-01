# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
# =============================================================================
# Pinned third-party dependency versions, URLs, and checksums.
#
# Every external artifact the build may fetch is pinned here with a SHA256 (or
# SHA1, for the Android tooling that only publishes SHA1). To upgrade a
# dependency: change the version, update the URL if the path changed, and
# replace the checksum with the one computed from the new artifact. Never bump
# a version without updating its checksum — downloads are hash-verified and
# will fail closed.
#
#   jsoncons  - header-only JSON + JSON Schema (build-only, not in public API)
#   OpenSSL   - crypto backend (JWT/JWKS)
#   POCO      - HTTP/SSE transport + networking
#   Zig       - cross-compilation toolchain (per host/arch prebuilt)
#   Android   - command-line tools + NDK for the AOSP target
# =============================================================================
set(CPPMCP_JSONCONS_VERSION "1.8.1")
set(CPPMCP_JSONCONS_URL
    "https://github.com/danielaparker/jsoncons/archive/refs/tags/v1.8.1.tar.gz")
set(CPPMCP_JSONCONS_SHA256
    "05657792d92f55be3e6494036c414e9d94237e3959fa46b073fdc712f4a9e56d")

set(CPPMCP_OPENSSL_VERSION "3.5.7")
set(CPPMCP_OPENSSL_SHA256
    "a8c0d28a529ca480f9f36cf5792e2cd21984552a3c8e4aa11a24aa31aeac98e8")

set(CPPMCP_POCO_VERSION "1.15.2")
set(CPPMCP_POCO_SHA256
    "aed7f94b3ea6a0d22f3bebaa368c76def029a5a45c9b3ea105e19e84e3530b3f")

set(CPPMCP_ZIG_VERSION "0.16.0")
set(CPPMCP_ZIG_AARCH64_MACOS_SHA256
    "b23d70deaa879b5c2d486ed3316f7eaa53e84acf6fc9cc747de152450d401489")
set(CPPMCP_ZIG_X86_64_MACOS_SHA256
    "0387557ed1877bc6a2e1802c8391953baddba76081876301c522f52977b52ba7")
set(CPPMCP_ZIG_AARCH64_LINUX_SHA256
    "ea4b09bfb22ec6f6c6ceac57ab63efb6b46e17ab08d21f69f3a48b38e1534f17")
set(CPPMCP_ZIG_X86_64_LINUX_SHA256
    "70e49664a74374b48b51e6f3fdfbf437f6395d42509050588bd49abe52ba3d00")
set(CPPMCP_ZIG_X86_64_WINDOWS_SHA256
    "68659eb5f1e4eb1437a722f1dd889c5a322c9954607f5edcf337bc3684a75a7e")
set(CPPMCP_ZIG_AARCH64_WINDOWS_SHA256
    "aee38316ee4111717900f45dd3130145c39289e105541d737eb8c5ed653c78ef")

set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_VERSION "17.0")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_ARCHIVE
    "commandlinetools-linux-12700392_latest.zip")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_SIZE "163426701")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_SHA1
    "da3424ea38b72d85258174a76aa286b7d4e0b700")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_ARCHIVE
    "commandlinetools-mac-12700392_latest.zip")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_SIZE "142285185")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_SHA1
    "625e146cf61d6b4fbdfdd9ad34105af23b0486c2")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_ARCHIVE
    "commandlinetools-win-12700392_latest.zip")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_SIZE "141848100")
set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_SHA1
    "4a0902fb473afb7ce90a0ff6181d997138a15d9c")
set(CPPMCP_ANDROID_NDK_VERSION "28.2.13676358")
