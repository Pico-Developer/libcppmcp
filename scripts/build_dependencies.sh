#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Builds the mandatory static OpenSSL and POCO dependencies for a target that
# cannot use host package-manager libraries (cross builds, or hosts without
# dev packages).
#
# Usage: build_dependencies.sh <platform> <architecture> [options]
# Downloads pinned, checksum-verified source tarballs (versions/hashes in
# cmake/CppMcpDependencies.cmake), builds static libs with the platform's
# toolchain, and installs them under a per-target prefix that build_platform.sh
# then points CMake at. Outputs are cached and skipped when already present.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PLATFORM="${1:-}"
ARCHITECTURE="${2:-}"
shift $(( $# > 0 ? 1 : 0 ))
shift $(( $# > 0 ? 1 : 0 ))
INSTALL_MISSING_POLICY="prompt"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --install-missing)
      INSTALL_MISSING_POLICY="install"
      ;;
    --no-install-missing)
      INSTALL_MISSING_POLICY="fail"
      ;;
    *)
      printf 'dependencies: unknown option %s\n' "$1" >&2
      exit 2
      ;;
  esac
  shift
done

source "${ROOT_DIR}/scripts/build_tools.sh"

OPENSSL_VERSION="$(dependency_value CPPMCP_OPENSSL_VERSION)"
OPENSSL_SHA256="$(dependency_value CPPMCP_OPENSSL_SHA256)"
OPENSSL_URL="https://github.com/openssl/openssl/releases/download/openssl-${OPENSSL_VERSION}/openssl-${OPENSSL_VERSION}.tar.gz"
POCO_VERSION="$(dependency_value CPPMCP_POCO_VERSION)"
POCO_SHA256="$(dependency_value CPPMCP_POCO_SHA256)"
POCO_URL="https://github.com/pocoproject/poco/archive/refs/tags/poco-${POCO_VERSION}-release.tar.gz"

CACHE_ROOT="${CPPMCP_DEPENDENCY_CACHE_DIR:-${ROOT_DIR}/build/dependencies}"
DOWNLOAD_ROOT="${CACHE_ROOT}/downloads"
SOURCE_ROOT="${CACHE_ROOT}/sources"
TARGET_ROOT="${CACHE_ROOT}/targets/${PLATFORM}-${ARCHITECTURE}"
PREFIX="${TARGET_ROOT}/prefix"
STAMP_FILE="${TARGET_ROOT}/.cppmcp-dependency-profile"
OPENSSL_PROFILE_FILE="${TARGET_ROOT}/.cppmcp-openssl-profile"
POCO_PROFILE_FILE="${TARGET_ROOT}/.cppmcp-poco-profile"
JOBS="${JOBS:-4}"

log() {
  printf 'dependencies: %s\n' "$*" >&2
}

die() {
  log "ERROR: $*"
  exit 1
}

usage() {
  cat >&2 <<'EOF'
Usage:
  ./scripts/build_dependencies.sh macos arm64|x64 [install-policy]
  ./scripts/build_dependencies.sh linux arm64|x64 [install-policy]
  ./scripts/build_dependencies.sh windows x64 [install-policy]
  ./scripts/build_dependencies.sh aosp arm64-v8a|armeabi-v7a|x86|x86_64 [install-policy]

Install policy:
  --install-missing      Install supported missing tools without prompting.
  --no-install-missing   Fail instead of prompting for missing tools.

Required environment:
  Zig targets: CPPMCP_ZIG_EXECUTABLE
  AOSP:        ANDROID_NDK_HOME or ANDROID_NDK_ROOT

Optional environment:
  CPPMCP_DEPENDENCY_CACHE_DIR  Download/build cache root.
  JOBS                         Parallel build count.
EOF
}

require_command() {
  command_is_available "$1" ||
    die "$1 is required to build mandatory target dependencies"
}

verify_dependency_prefix() {
  local prefix="$1"
  [[ -f "${prefix}/lib/cmake/OpenSSL/OpenSSLConfig.cmake" ]] &&
    [[ -f "${prefix}/lib/cmake/Poco/PocoConfig.cmake" ]] &&
    [[ -f "${prefix}/lib/libcrypto.a" ]] &&
    [[ -f "${prefix}/lib/libssl.a" ]] &&
    [[ -f "${prefix}/lib/libPocoFoundation.a" ]] &&
    [[ -f "${prefix}/lib/libPocoNet.a" ]] &&
    [[ -f "${prefix}/lib/libPocoNetSSL.a" ]] &&
    [[ -f "${prefix}/lib/libPocoCrypto.a" ]] &&
    [[ -f "${prefix}/lib/libPocoJSON.a" ]] &&
    [[ -f "${prefix}/lib/libPocoUtil.a" ]]
}

download_verified() {
  local url="$1"
  local output="$2"
  local sha256="$3"
  cmake \
    -DURL="${url}" \
    -DOUTPUT="${output}" \
    -DSHA256="${sha256}" \
    -P "${ROOT_DIR}/cmake/download_verified.cmake" >&2
}

extract_source() {
  local archive="$1"
  local destination="$2"
  local expected_directory="$3"
  if [[ -d "${destination}/${expected_directory}" ]]; then
    return
  fi
  rm -rf "${destination}"
  mkdir -p "${destination}"
  (
    cd "${destination}"
    cmake -E tar xzf "${archive}"
  ) >&2
  [[ -d "${destination}/${expected_directory}" ]] ||
    die "archive did not contain ${expected_directory}"
}

write_wrapper() {
  local path="$1"
  local tool="$2"
  shift 2
  {
    printf '#!/usr/bin/env bash\n'
    printf 'set -euo pipefail\n'
    printf 'exec %q' "${tool}"
    local argument
    for argument in "$@"; do
      printf ' %q' "${argument}"
    done
    printf ' "$@"\n'
  } >"${path}"
  chmod +x "${path}"
}

prepare_zig_tools() {
  local target="$1"
  local zig="${CPPMCP_ZIG_EXECUTABLE:-${RESOLVED_ZIG:-}}"
  [[ -n "${zig}" && -x "${zig}" ]] ||
    die "set CPPMCP_ZIG_EXECUTABLE to the Zig executable"

  TOOL_ROOT="${TARGET_ROOT}/tools"
  rm -rf "${TOOL_ROOT}"
  mkdir -p "${TOOL_ROOT}"
  write_wrapper "${TOOL_ROOT}/cc" "${zig}" cc -target "${target}"
  write_wrapper "${TOOL_ROOT}/c++" "${zig}" c++ -target "${target}"
  write_wrapper "${TOOL_ROOT}/ar" "${zig}" ar
  write_wrapper "${TOOL_ROOT}/ranlib" "${zig}" ranlib
  write_wrapper "${TOOL_ROOT}/rc" "${zig}" rc
  if [[ "$(host_platform)" == "windows" ]]; then
    local zig_windows
    zig_windows="$(cygpath -w "${zig}")"
    cat >"${TOOL_ROOT}/rc.cmd" <<EOF
@echo off
"${zig_windows}" rc %*
EOF
  fi
  export CPPMCP_ZIG_EXECUTABLE="${zig}"
}

prepare_apple_tools() {
  local architecture="$1"
  local apple_arch
  case "${architecture}" in
    arm64) apple_arch="arm64" ;;
    x64) apple_arch="x86_64" ;;
    *) die "unsupported macOS architecture ${architecture}" ;;
  esac

  TOOL_ROOT="${TARGET_ROOT}/tools"
  rm -rf "${TOOL_ROOT}"
  mkdir -p "${TOOL_ROOT}"
  write_wrapper "${TOOL_ROOT}/cc" xcrun clang -arch "${apple_arch}"
  write_wrapper "${TOOL_ROOT}/c++" xcrun clang++ -arch "${apple_arch}"
  write_wrapper "${TOOL_ROOT}/ar" xcrun ar
  write_wrapper "${TOOL_ROOT}/ranlib" xcrun ranlib
}

android_host_tag() {
  local prebuilt_root="$1"
  local candidate
  for candidate in "${prebuilt_root}"/*; do
    if [[ -d "${candidate}/bin" ]]; then
      basename "${candidate}"
      return 0
    fi
  done
  return 1
}

prepare_android_tools() {
  local ndk_root="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
  [[ -n "${ndk_root}" &&
    -f "${ndk_root}/build/cmake/android.toolchain.cmake" ]] ||
    die "ANDROID_NDK_HOME or ANDROID_NDK_ROOT must name an Android NDK"

  local prebuilt_root="${ndk_root}/toolchains/llvm/prebuilt"
  local host_tag
  host_tag="$(android_host_tag "${prebuilt_root}")" ||
    die "Android NDK LLVM prebuilt toolchain was not found"
  TOOL_ROOT="${prebuilt_root}/${host_tag}/bin"
  export ANDROID_NDK_ROOT="${ndk_root}"
  export PATH="${TOOL_ROOT}:${PATH}"
}

prepare_profile() {
  TOOLCHAIN_ARGS=()
  OPENSSL_ENV=()
  OPENSSL_EXTRA_OPTION=""
  POCO_EXTRA_OPTION=""

  case "${PLATFORM}" in
    macos)
      case "${ARCHITECTURE}" in
        arm64)
          OPENSSL_TARGET="darwin64-arm64"
          ZIG_TARGET="aarch64-macos"
          APPLE_ARCH="arm64"
          ;;
        x64)
          OPENSSL_TARGET="darwin64-x86_64"
          ZIG_TARGET="x86_64-macos"
          APPLE_ARCH="x86_64"
          ;;
        *) die "unsupported macOS architecture ${ARCHITECTURE}" ;;
      esac
      if [[ "$(host_platform)" == "macos" ]]; then
        prepare_apple_tools "${ARCHITECTURE}"
        TOOLCHAIN_ARGS=("-DCMAKE_OSX_ARCHITECTURES=${APPLE_ARCH}")
        PROFILE_TOOLCHAIN="apple:${APPLE_ARCH}:$(xcrun --find clang)"
      else
        prepare_zig_tools "${ZIG_TARGET}"
        TOOLCHAIN_ARGS=(
          "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake"
          "-DCPPMCP_ZIG_EXECUTABLE=${CPPMCP_ZIG_EXECUTABLE}"
          "-DCPPMCP_ZIG_TARGET=${ZIG_TARGET}"
          "-DCPPMCP_ZIG_SYSTEM_NAME=Darwin"
        )
        PROFILE_TOOLCHAIN="zig:${ZIG_TARGET}:${CPPMCP_ZIG_EXECUTABLE}"
      fi
      OPENSSL_ENV=(
        "CC=${TOOL_ROOT}/cc"
        "CXX=${TOOL_ROOT}/c++"
        "AR=${TOOL_ROOT}/ar"
        "RANLIB=${TOOL_ROOT}/ranlib"
      )
      ;;
    linux)
      case "${ARCHITECTURE}" in
        arm64)
          OPENSSL_TARGET="linux-aarch64"
          ZIG_TARGET="aarch64-linux-gnu"
          ;;
        x64)
          OPENSSL_TARGET="linux-x86_64"
          ZIG_TARGET="x86_64-linux-gnu"
          ;;
        *) die "unsupported Linux architecture ${ARCHITECTURE}" ;;
      esac
      prepare_zig_tools "${ZIG_TARGET}"
      TOOLCHAIN_ARGS=(
        "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake"
        "-DCPPMCP_ZIG_EXECUTABLE=${CPPMCP_ZIG_EXECUTABLE}"
        "-DCPPMCP_ZIG_TARGET=${ZIG_TARGET}"
        "-DCPPMCP_ZIG_SYSTEM_NAME=Linux"
      )
      OPENSSL_ENV=(
        "CC=${TOOL_ROOT}/cc"
        "CXX=${TOOL_ROOT}/c++"
        "AR=${TOOL_ROOT}/ar"
        "RANLIB=${TOOL_ROOT}/ranlib"
      )
      PROFILE_TOOLCHAIN="zig:${ZIG_TARGET}:${CPPMCP_ZIG_EXECUTABLE}"
      ;;
    windows)
      [[ "${ARCHITECTURE}" == "x64" ]] ||
        die "only Windows x64 is supported"
      OPENSSL_TARGET="mingw64"
      ZIG_TARGET="x86_64-windows-gnu"
      prepare_zig_tools "${ZIG_TARGET}"
      local message_compiler="${ROOT_DIR}/scripts/poco_message_compiler.py"
      if [[ "$(host_platform)" == "windows" ]]; then
        local python_windows
        local compiler_windows
        python_windows="$(cygpath -w "${RESOLVED_PYTHON}")"
        compiler_windows="$(cygpath -w "${message_compiler}")"
        cat >"${TOOL_ROOT}/poco-message-compiler.cmd" <<EOF
@echo off
"${python_windows}" "${compiler_windows}" %*
EOF
        message_compiler="${TOOL_ROOT}/poco-message-compiler.cmd"
      fi
      TOOLCHAIN_ARGS=(
        "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake"
        "-DCPPMCP_ZIG_EXECUTABLE=${CPPMCP_ZIG_EXECUTABLE}"
        "-DCPPMCP_ZIG_TARGET=${ZIG_TARGET}"
        "-DCPPMCP_ZIG_SYSTEM_NAME=Windows"
        "-DCMAKE_RC_COMPILER=$(
          [[ "$(host_platform)" == "windows" ]] &&
            printf '%s' "${TOOL_ROOT}/rc.cmd" ||
            printf '%s' "${TOOL_ROOT}/rc"
        )"
        "-DCMAKE_MC_COMPILER=${message_compiler}"
      )
      OPENSSL_ENV=(
        "CC=${TOOL_ROOT}/cc"
        "CXX=${TOOL_ROOT}/c++"
        "AR=${TOOL_ROOT}/ar"
        "RANLIB=${TOOL_ROOT}/ranlib"
        "RC=${TOOL_ROOT}/rc"
        "WINDRES=${TOOL_ROOT}/rc"
      )
      OPENSSL_EXTRA_OPTION="no-asm"
      PROFILE_TOOLCHAIN="zig:${ZIG_TARGET}:${CPPMCP_ZIG_EXECUTABLE}"
      ;;
    aosp)
      prepare_android_tools
      case "${ARCHITECTURE}" in
        arm64-v8a) OPENSSL_TARGET="android-arm64" ;;
        armeabi-v7a) OPENSSL_TARGET="android-arm" ;;
        x86) OPENSSL_TARGET="android-x86" ;;
        x86_64) OPENSSL_TARGET="android-x86_64" ;;
        *) die "unsupported Android ABI ${ARCHITECTURE}" ;;
      esac
      local android_platform="${ANDROID_PLATFORM:-android-24}"
      TOOLCHAIN_ARGS=(
        "-DCMAKE_TOOLCHAIN_FILE=${ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake"
        "-DANDROID_ABI=${ARCHITECTURE}"
        "-DANDROID_PLATFORM=${android_platform}"
      )
      OPENSSL_ENV=("ANDROID_NDK_ROOT=${ANDROID_NDK_ROOT}")
      POCO_EXTRA_OPTION="-DPOCO_NO_FORK_EXEC=ON"
      PROFILE_TOOLCHAIN="android:${ARCHITECTURE}:${android_platform}:${ANDROID_NDK_ROOT}"
      ;;
    *)
      die "unsupported platform ${PLATFORM}"
      ;;
  esac
}

build_openssl() {
  local archive="${DOWNLOAD_ROOT}/openssl-${OPENSSL_VERSION}.tar.gz"
  local source_parent="${SOURCE_ROOT}/openssl-${OPENSSL_VERSION}"
  local source_template="${source_parent}/openssl-${OPENSSL_VERSION}"
  local build_source="${TARGET_ROOT}/openssl-source"

  if [[ -f "${PREFIX}/lib/cmake/OpenSSL/OpenSSLConfig.cmake" ]] &&
    [[ -f "${PREFIX}/lib/libcrypto.a" ]] &&
    [[ -f "${PREFIX}/lib/libssl.a" ]]; then
    log "using completed OpenSSL build in ${PREFIX}"
    return
  fi

  download_verified "${OPENSSL_URL}" "${archive}" "${OPENSSL_SHA256}"
  extract_source "${archive}" "${source_parent}" "openssl-${OPENSSL_VERSION}"
  rm -rf "${build_source}"
  cmake -E copy_directory "${source_template}" "${build_source}" >&2

  log "configuring OpenSSL ${OPENSSL_VERSION} for ${PLATFORM}/${ARCHITECTURE}"
  (
    cd "${build_source}"
    local configure_command=(
      env
      "${OPENSSL_ENV[@]}"
      "${RESOLVED_PERL}"
      ./Configure
      "${OPENSSL_TARGET}" \
      "--prefix=${PREFIX}" \
      "--openssldir=${PREFIX}/ssl" \
      "--libdir=lib" \
      no-shared
      no-tests
      no-apps
      no-docs
      no-module
    )
    if [[ -n "${OPENSSL_EXTRA_OPTION}" ]]; then
      configure_command+=("${OPENSSL_EXTRA_OPTION}")
    fi
    "${configure_command[@]}"
    "${RESOLVED_MAKE}" -s -j"${JOBS}" build_libs
    "${RESOLVED_MAKE}" -s install_sw
  ) >&2
}

patch_poco_source() {
  local source="$1"

  "${RESOLVED_PYTHON}" - \
    "${source}/CMakeLists.txt" \
    "${source}/Crypto/cmake/PocoCryptoConfig.cmake" \
    "${source}/NetSSL_OpenSSL/cmake/PocoNetSSLConfig.cmake" <<'PY'
from pathlib import Path
import sys

root_cmake = Path(sys.argv[1])
crypto_config = Path(sys.argv[2])
netssl_config = Path(sys.argv[3])

root_contents = root_cmake.read_text(encoding="utf-8")
old_standard_selection = """\
# Detect if compiler supports C++20 standard (preferred)
include(CXX2x)
check_for_cxx20_compiler(CXX20_COMPILER)

if (EMSCRIPTEN)
\tset(CXX20_COMPILER OFF)
endif()

if(CXX20_COMPILER)
\tset(CMAKE_CXX_STANDARD 20)
\tmessage(STATUS "Building Poco with C++20 standard")
else()
\t# Fall back to C++17
\tinclude(CXX1x)
\tcheck_for_cxx17_compiler(CXX17_COMPILER)
\tif(NOT CXX17_COMPILER)
\t\tmessage(FATAL_ERROR "Compiler does not support C++17 or later.")
\tendif()
\tset(CMAKE_CXX_STANDARD 17)
\tmessage(STATUS "Building Poco with C++17 standard (C++20 not available)")
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
"""
new_standard_selection = """\
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
message(STATUS "Building Poco with C++17 standard")
"""
if new_standard_selection not in root_contents:
    if old_standard_selection not in root_contents:
        raise SystemExit(
            f"{root_cmake}: pinned POCO C++ standard selection changed"
        )
    root_contents = root_contents.replace(
        old_standard_selection,
        new_standard_selection,
        1,
    )

old_root = "\tfind_package(OpenSSL 1.1.1 REQUIRED)"
new_root = "\tfind_package(OpenSSL 3 CONFIG REQUIRED)"
if new_root not in root_contents:
    if old_root not in root_contents:
        raise SystemExit(
            f"{root_cmake}: pinned POCO OpenSSL lookup changed"
        )
    root_contents = root_contents.replace(old_root, new_root, 1)
root_cmake.write_text(root_contents, encoding="utf-8")

for config_file in (crypto_config, netssl_config):
    contents = config_file.read_text(encoding="utf-8")
    old = "find_dependency(OpenSSL REQUIRED COMPONENTS "
    if "find_dependency(OpenSSL 3 CONFIG REQUIRED)" in contents:
        continue
    matching_lines = [
        line for line in contents.splitlines() if line.startswith(old)
    ]
    if len(matching_lines) != 1:
        raise SystemExit(
            f"{config_file}: pinned POCO OpenSSL dependency changed"
        )
    config_file.write_text(
        contents.replace(
            matching_lines[0],
            "find_dependency(OpenSSL 3 CONFIG REQUIRED)",
            1,
        ),
        encoding="utf-8",
    )
PY

  if [[ "${PLATFORM}" != "windows" ]]; then
    return
  fi

  "${RESOLVED_PYTHON}" - \
    "${source}/Foundation/include/Poco/Platform.h" <<'PY'
from pathlib import Path
import sys

platform_header = Path(sys.argv[1])
contents = platform_header.read_text(encoding="utf-8")
old = """\
\t#if __has_include(<cxxabi.h>)
\t\t#define POCO_HAVE_CXXABI_H
\t#endif
"""
new = old + """\
\t#if defined (__MINGW32__) || defined (__MINGW64__) || defined(MINGW32)
\t\t#define POCO_COMPILER_MINGW
\t#endif
"""
if new in contents:
    raise SystemExit(0)
if old not in contents:
    raise SystemExit(
        f"{platform_header}: pinned POCO compiler-detection block changed"
    )
platform_header.write_text(contents.replace(old, new, 1), encoding="utf-8")
PY

  local cmake_file
  for cmake_file in \
    "${source}/CMakeLists.txt" \
    "${source}/cmake/PocoMacros.cmake"; do
    "${RESOLVED_PYTHON}" - "${cmake_file}" <<'PY'
from pathlib import Path
import sys

cmake_file = Path(sys.argv[1])
contents = cmake_file.read_text(encoding="utf-8")
old = """\
if(WIN32)
\tset(PocoConfigPackageLocation "cmake")
else()
\tset(PocoConfigPackageLocation "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
endif()
"""
indented_old = """\
\tif(WIN32)
\t\tset(PocoConfigPackageLocation "cmake")
\telse()
\t\tset(PocoConfigPackageLocation "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
\tendif()
"""
new = """\
set(PocoConfigPackageLocation "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
"""
indented_new = """\
\tset(PocoConfigPackageLocation "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}")
"""
if old in contents:
    cmake_file.write_text(contents.replace(old, new, 1), encoding="utf-8")
elif indented_old in contents:
    cmake_file.write_text(
        contents.replace(indented_old, indented_new, 1),
        encoding="utf-8",
    )
elif 'set(PocoConfigPackageLocation "cmake")' in contents:
    raise SystemExit(
        f"{cmake_file}: pinned POCO package-location block changed"
    )
elif new not in contents and indented_new not in contents:
    raise SystemExit(
        f"{cmake_file}: normalized POCO package location is missing"
    )
PY
  done
}

build_poco() {
  local archive="${DOWNLOAD_ROOT}/poco-${POCO_VERSION}.tar.gz"
  local source_parent="${SOURCE_ROOT}/poco-${POCO_VERSION}"
  local source="${source_parent}/poco-poco-${POCO_VERSION}-release"
  local build_directory="${TARGET_ROOT}/poco-build"

  if [[ -f "${PREFIX}/lib/cmake/Poco/PocoConfig.cmake" ]] &&
    [[ -f "${PREFIX}/lib/libPocoFoundation.a" ]] &&
    [[ -f "${PREFIX}/lib/libPocoNet.a" ]] &&
    [[ -f "${PREFIX}/lib/libPocoNetSSL.a" ]] &&
    [[ -f "${PREFIX}/lib/libPocoCrypto.a" ]] &&
    [[ -f "${PREFIX}/lib/libPocoJSON.a" ]] &&
    [[ -f "${PREFIX}/lib/libPocoUtil.a" ]]; then
    log "using completed POCO build in ${PREFIX}"
    return
  fi

  download_verified "${POCO_URL}" "${archive}" "${POCO_SHA256}"
  extract_source "${archive}" "${source_parent}" \
    "poco-poco-${POCO_VERSION}-release"
  patch_poco_source "${source}"
  rm -rf "${build_directory}"

  log "configuring POCO ${POCO_VERSION} for ${PLATFORM}/${ARCHITECTURE}"
  local configure_command=(
    cmake
    -S "${source}" \
    -B "${build_directory}" \
    -G Ninja \
    "-DCMAKE_MAKE_PROGRAM=${RESOLVED_NINJA}" \
    -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_INSTALL_PREFIX=${PREFIX}" \
    "-DCMAKE_PREFIX_PATH=${PREFIX}" \
    -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON \
    "-DOpenSSL_DIR=${PREFIX}/lib/cmake/OpenSSL" \
    -DBUILD_SHARED_LIBS=OFF \
    -DPOCO_MINIMAL_BUILD=ON \
    -DENABLE_NET=ON \
    -DENABLE_NETSSL=ON \
    -DENABLE_CRYPTO=ON \
    -DENABLE_UTIL=ON \
    -DENABLE_JSON=ON \
    -DENABLE_XML=OFF \
    -DENABLE_ENCODINGS=OFF \
    -DENABLE_TESTS=OFF \
    -DENABLE_SAMPLES=OFF \
    -DENABLE_FASTLOGGER=OFF \
    -DPOCO_UNBUNDLED=OFF \
    "${TOOLCHAIN_ARGS[@]}"
  )
  if [[ -n "${POCO_EXTRA_OPTION}" ]]; then
    configure_command+=("${POCO_EXTRA_OPTION}")
  fi
  "${configure_command[@]}" >&2
  cmake --build "${build_directory}" --parallel "${JOBS}" >&2
  cmake --install "${build_directory}" >&2
}

normalize_poco_package() {
  local package_directory="${PREFIX}/lib/cmake/Poco"
  "${RESOLVED_PYTHON}" - "${package_directory}" <<'PY'
from pathlib import Path
import re
import sys

package_directory = Path(sys.argv[1])
root_config = package_directory / "PocoConfig.cmake"
root_contents = root_config.read_text(encoding="utf-8")
find_component = re.compile(
    r"""    find_package\(Poco\$\{module\}
        \$\{_Poco_FIND_PARTS_QUIET\}
        \$\{_Poco_FIND_PARTS_REQUIRED\}
        PATHS "\$\{_Poco_install_prefix\}" NO_DEFAULT_PATH
    \)"""
)
direct_component = """\
    include("${_Poco_install_prefix}/Poco${module}Config.cmake")
    set(Poco${module}_FOUND True)"""
if direct_component not in root_contents:
    root_contents, replacement_count = find_component.subn(
        direct_component,
        root_contents,
        count=1,
    )
    if replacement_count != 1:
        raise SystemExit(
            f"{root_config}: pinned POCO component lookup changed"
        )
    root_config.write_text(root_contents, encoding="utf-8")

poco_dependency = re.compile(
    r"^[ \t]*find_dependency\(Poco([A-Za-z0-9_]+)\)$",
    re.MULTILINE,
)
openssl_dependency = re.compile(
    r"^[ \t]*find_dependency\(OpenSSL 3 CONFIG REQUIRED\)$",
    re.MULTILINE,
)
for component_config in package_directory.glob("Poco*Config.cmake"):
    if component_config == root_config:
        continue
    contents = component_config.read_text(encoding="utf-8")
    contents = poco_dependency.sub(
        r"""if(NOT TARGET Poco::\1)
    include("${CMAKE_CURRENT_LIST_DIR}/Poco\1Config.cmake")
endif()""",
        contents,
    )
    contents = openssl_dependency.sub(
        r"""if(NOT TARGET OpenSSL::Crypto)
    include("${CMAKE_CURRENT_LIST_DIR}/../OpenSSL/OpenSSLConfig.cmake")
endif()""",
        contents,
    )
    component_config.write_text(contents, encoding="utf-8")
PY
}

copy_license_texts() {
  local openssl_source="${SOURCE_ROOT}/openssl-${OPENSSL_VERSION}/openssl-${OPENSSL_VERSION}"
  local poco_source="${SOURCE_ROOT}/poco-${POCO_VERSION}/poco-poco-${POCO_VERSION}-release"
  local license_root="${PREFIX}/share/licenses/CppMcp/third_party"
  mkdir -p "${license_root}/openssl" "${license_root}/poco"
  cmake -E copy_if_different \
    "${openssl_source}/LICENSE.txt" \
    "${license_root}/openssl/LICENSE.txt"
  cmake -E copy_if_different \
    "${poco_source}/LICENSE" \
    "${license_root}/poco/LICENSE"
  cmake -E copy_if_different \
    "${poco_source}/dependencies/README.md" \
    "${license_root}/poco/BUNDLED_DEPENDENCIES.md"
  {
    printf '# Bundled POCO Dependency License Texts\n\n'
    printf 'These notices apply to code embedded in the static POCO libraries.\n\n'
    sed -n '1,42p' \
      "${poco_source}/dependencies/zlib/src/zlib.h"
    printf '\n---\n\n'
    sed -n '1,47p' \
      "${poco_source}/dependencies/pcre2/src/pcre2_compile.c"
    printf '\n---\n\n'
    sed -n '1,29p' \
      "${poco_source}/dependencies/utf8proc/src/utf8proc.h"
    printf '\n---\n\n'
    sed -n '1,29p' \
      "${poco_source}/dependencies/v8_double_conversion/src/double-conversion.h"
    printf '\n---\n\n'
    sed -n '1,29p' \
      "${poco_source}/dependencies/tessil/include/Poco/ordered_hash.h"
    if [[ "${PLATFORM}" == "windows" ]]; then
      printf '\n---\n\n'
      sed -n '1,35p' \
        "${poco_source}/dependencies/wepoll/src/wepoll.c"
    fi
  } >"${license_root}/poco/BUNDLED_LICENSES.md"
}

if [[ -z "${PLATFORM}" || -z "${ARCHITECTURE}" ]]; then
  usage
  exit 2
fi

ensure_common_build_tools
ensure_dependency_source_tools
prepare_profile

OPENSSL_PROFILE="version=1;openssl=${OPENSSL_VERSION}"
OPENSSL_PROFILE+=";platform=${PLATFORM};arch=${ARCHITECTURE}"
OPENSSL_PROFILE+=";toolchain=${PROFILE_TOOLCHAIN}"
OPENSSL_PROFILE+=";openssl_target=${OPENSSL_TARGET}"
if [[ "${PLATFORM}" == "aosp" ]]; then
  OPENSSL_PROFILE+=";android_api=compiler-default"
fi
OPENSSL_PROFILE+=";perl=$("${RESOLVED_PERL}" -e 'print $^V')"
OPENSSL_PROFILE+=";make=$("${RESOLVED_MAKE}" --version | head -1)"
POCO_PROFILE="version=4;poco=${POCO_VERSION};openssl=${OPENSSL_VERSION}"
POCO_PROFILE+=";platform=${PLATFORM};arch=${ARCHITECTURE}"
POCO_PROFILE+=";toolchain=${PROFILE_TOOLCHAIN}"
POCO_PROFILE+=";cmake=$(cmake --version | head -1)"
PROFILE="${OPENSSL_PROFILE};${POCO_PROFILE}"

if [[ -f "${STAMP_FILE}" ]] &&
  [[ "$(cat "${STAMP_FILE}")" == "${PROFILE}" ]] &&
  verify_dependency_prefix "${PREFIX}"; then
  normalize_poco_package
  copy_license_texts
  log "using cached target dependencies in ${PREFIX}"
  printf '%s\n' "${PREFIX}"
  exit 0
fi

if [[ ! -f "${OPENSSL_PROFILE_FILE}" ]] ||
  [[ "$(cat "${OPENSSL_PROFILE_FILE}")" != "${OPENSSL_PROFILE}" ]]; then
  rm -rf "${TARGET_ROOT}"
  mkdir -p "${TARGET_ROOT}" "${PREFIX}"
  printf '%s\n' "${OPENSSL_PROFILE}" >"${OPENSSL_PROFILE_FILE}"
else
  mkdir -p "${TARGET_ROOT}" "${PREFIX}"
  if [[ ! -f "${POCO_PROFILE_FILE}" ]] ||
    [[ "$(cat "${POCO_PROFILE_FILE}")" != "${POCO_PROFILE}" ]]; then
    rm -rf \
      "${TARGET_ROOT}/poco-build" \
      "${PREFIX}/include/Poco" \
      "${PREFIX}/lib/cmake/Poco" \
      "${PREFIX}/share/licenses/CppMcp/third_party/poco"
    rm -f "${PREFIX}"/lib/libPoco*.a
  fi
fi
prepare_profile
printf '%s\n' "${OPENSSL_PROFILE}" >"${OPENSSL_PROFILE_FILE}"
printf '%s\n' "${POCO_PROFILE}" >"${POCO_PROFILE_FILE}"
build_openssl
build_poco
normalize_poco_package
copy_license_texts
verify_dependency_prefix "${PREFIX}" ||
  die "dependency build completed without all required artifacts"
printf '%s\n' "${PROFILE}" >"${STAMP_FILE}"
printf '%s\n' "${PREFIX}"
