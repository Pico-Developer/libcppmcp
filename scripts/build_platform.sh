#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Configures and builds libCppMcp for one supported target platform.
#
# Called once per platform by build.sh. Selects the toolchain (host, Zig cross,
# or Android NDK), ensures static OpenSSL/POCO exist (invoking
# build_dependencies.sh for cross targets), then configures and builds with
# CMake and installs into INSTALL_PREFIX. Reads BUILD_TYPE / BUILD_DIR /
# INSTALL_PREFIX / CPPMCP_BUILD_COMPONENT from the environment.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PLATFORM="${1:-}"
shift $(( $# > 0 ? 1 : 0 ))
BUILD_TYPE="${BUILD_TYPE:-Release}"
INSTALL_PREFIX="${INSTALL_PREFIX:-}"
BUILD_COMPONENT="${CPPMCP_BUILD_COMPONENT:-all}"
INSTALL_MISSING_POLICY="prompt"
DEPENDENCY_PREFIX=""
VALIDATE_LIBRARY_PACKAGE=1
EXPECT_EXAMPLES=0
EXPECT_REFERENCE_SERVER=0
INSTALL_STAGING_DIR=""
INSTALL_BACKUP_DIR=""

cleanup_staging() {
  if [[ -n "${INSTALL_STAGING_DIR}" ]]; then
    rm -rf "${INSTALL_STAGING_DIR}"
  fi
  if [[ -n "${INSTALL_BACKUP_DIR}" ]]; then
    if [[ ! -d "${INSTALL_PREFIX}" && -d "${INSTALL_BACKUP_DIR}" ]]; then
      mv "${INSTALL_BACKUP_DIR}" "${INSTALL_PREFIX}"
    else
      rm -rf "${INSTALL_BACKUP_DIR}"
    fi
  fi
}

trap cleanup_staging EXIT

usage() {
  cat <<'EOF'
Usage:
  ./scripts/build_platform.sh macos [--install-missing|--no-install-missing]
  ./scripts/build_platform.sh linux [--install-missing|--no-install-missing]
  ./scripts/build_platform.sh windows [--install-missing|--no-install-missing]
  ./scripts/build_platform.sh aosp [--install-missing|--no-install-missing]

Environment:
  BUILD_TYPE=Release|Debug
  BUILD_DIR=<CMake build directory>
  INSTALL_PREFIX=<installed package output>
  JOBS=<parallel jobs>
  CPPMCP_BUILD_COMPONENT=all|library|examples

Cross compilation:
  CPPMCP_MACOS_ARCH=arm64|x64
  CPPMCP_LINUX_ARCH=arm64|x64
  CPPMCP_WINDOWS_ARCH=x64

AOSP:
  Set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT) and optionally ANDROID_ABI
  (default arm64-v8a), ANDROID_PLATFORM (default android-24), and
  CMAKE_MAKE_PROGRAM when Ninja is not on PATH.
EOF
}

if [[ -z "${PLATFORM}" ]]; then
  usage
  exit 2
fi

while [[ $# -gt 0 ]]; do
  case "$1" in
    --install-missing)
      INSTALL_MISSING_POLICY="install"
      ;;
    --no-install-missing)
      INSTALL_MISSING_POLICY="fail"
      ;;
    *)
      printf 'build_platform: unknown option %s\n' "$1" >&2
      usage
      exit 2
      ;;
  esac
  shift
done

source "${ROOT_DIR}/scripts/build_tools.sh"

case "${BUILD_COMPONENT}" in
  all|library|examples) ;;
  *)
    printf 'build_platform: unsupported component %s\n' \
      "${BUILD_COMPONENT}" >&2
    exit 2
    ;;
esac

ensure_common_build_tools

if command_is_available sysctl; then
  DEFAULT_JOBS="$(sysctl -n hw.ncpu 2>/dev/null || printf '4')"
else
  DEFAULT_JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf '4')"
fi
JOBS="${JOBS:-${DEFAULT_JOBS}}"
BUILD_TYPE_LOWER="$(printf '%s' "${BUILD_TYPE}" | tr '[:upper:]' '[:lower:]')"
BUILD_DIR="${BUILD_DIR:-${ROOT_DIR}/build/${PLATFORM}-${BUILD_TYPE_LOWER}}"
INSTALL_PREFIX="${INSTALL_PREFIX:-${ROOT_DIR}/out/${PLATFORM}/${BUILD_TYPE_LOWER}}"
COMMON_ARGS=(
  -S "${ROOT_DIR}"
  -B "${BUILD_DIR}"
  -G Ninja
  "-DCMAKE_MAKE_PROGRAM=${RESOLVED_NINJA}"
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
  -DCMAKE_INSTALL_PREFIX="${INSTALL_PREFIX}"
  # First-party warnings are always on; -Werror is opt-in so a new compiler
  # diagnostic never breaks a local build. CI exports CPPMCP_WERROR=ON.
  "-DCPPMCP_WERROR=${CPPMCP_WERROR:-OFF}"
)

configure_target() {
  local target_profile="$1"
  local expected_archiver="$2"
  local expected_compiler_root="$3"
  shift 3

  local build_profile
  build_profile="version=2;platform=${PLATFORM};build_type=${BUILD_TYPE}"
  build_profile+=";component=${BUILD_COMPONENT};${target_profile}"
  prepare_cmake_build_directory \
    "${BUILD_DIR}" "${build_profile}" \
    "${expected_archiver}" "${expected_compiler_root}"
  cmake "${COMMON_ARGS[@]}" "$@"
  record_cmake_build_profile "${BUILD_DIR}" "${build_profile}"
}

stage_package() {
  INSTALL_STAGING_DIR="${INSTALL_PREFIX}.staging"
  rm -rf "${INSTALL_STAGING_DIR}"
  mkdir -p "$(dirname "${INSTALL_STAGING_DIR}")"
  if [[ -n "${DEPENDENCY_PREFIX}" ]]; then
    mkdir -p \
      "${INSTALL_STAGING_DIR}/include" \
      "${INSTALL_STAGING_DIR}/lib/cmake" \
      "${INSTALL_STAGING_DIR}/share/licenses/CppMcp/third_party"
    cmake -E copy_directory \
      "${DEPENDENCY_PREFIX}/include/Poco" \
      "${INSTALL_STAGING_DIR}/include/Poco"
    cmake -E copy_directory \
      "${DEPENDENCY_PREFIX}/include/openssl" \
      "${INSTALL_STAGING_DIR}/include/openssl"
    cmake -E copy_directory \
      "${DEPENDENCY_PREFIX}/lib/cmake/Poco" \
      "${INSTALL_STAGING_DIR}/lib/cmake/Poco"
    cmake -E copy_directory \
      "${DEPENDENCY_PREFIX}/lib/cmake/OpenSSL" \
      "${INSTALL_STAGING_DIR}/lib/cmake/OpenSSL"
    local dependency_library
    for dependency_library in \
      "${DEPENDENCY_PREFIX}"/lib/libPoco*.a \
      "${DEPENDENCY_PREFIX}/lib/libcrypto.a" \
      "${DEPENDENCY_PREFIX}/lib/libssl.a"; do
      [[ -f "${dependency_library}" ]] || continue
      cmake -E copy_if_different \
        "${dependency_library}" "${INSTALL_STAGING_DIR}/lib/"
    done
    if [[ -d "${DEPENDENCY_PREFIX}/share/licenses/CppMcp/third_party" ]]; then
      cmake -E copy_directory \
        "${DEPENDENCY_PREFIX}/share/licenses/CppMcp/third_party" \
        "${INSTALL_STAGING_DIR}/share/licenses/CppMcp/third_party"
    fi
  fi
  cmake --install "${BUILD_DIR}" --config "${BUILD_TYPE}" \
    --prefix "${INSTALL_STAGING_DIR}"
}

publish_package() {
  INSTALL_BACKUP_DIR="${INSTALL_PREFIX}.previous"
  if [[ -d "${INSTALL_BACKUP_DIR}" ]]; then
    if [[ -d "${INSTALL_PREFIX}" ]]; then
      rm -rf "${INSTALL_BACKUP_DIR}"
    else
      mv "${INSTALL_BACKUP_DIR}" "${INSTALL_PREFIX}"
    fi
  fi
  if [[ -d "${INSTALL_PREFIX}" ]]; then
    mv "${INSTALL_PREFIX}" "${INSTALL_BACKUP_DIR}"
  fi
  mv "${INSTALL_STAGING_DIR}" "${INSTALL_PREFIX}"
  INSTALL_STAGING_DIR=""
  rm -rf "${INSTALL_BACKUP_DIR}"
  INSTALL_BACKUP_DIR=""
}

build_target() {
  cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}" --parallel "${JOBS}"
  stage_package
}

validate_package() {
  local package_prefix="$1"
  local package_build_dir="${BUILD_DIR}-package-consumer"
  local arguments=(
    "${package_prefix}"
  )
  local index
  if [[ "${RUN_PACKAGE_CONSUMER:-0}" != "1" ]]; then
    arguments+=(--no-run)
  fi
  if [[ "${PACKAGE_CMAKE_ARG_COUNT:-0}" -gt 0 ||
        -n "${DEPENDENCY_PREFIX}" ]]; then
    arguments+=(--)
    index=1
    while [[ "${index}" -le "${PACKAGE_CMAKE_ARG_COUNT}" ]]; do
      arguments+=("${PACKAGE_CMAKE_ARGS[${index}]}")
      index=$((index + 1))
    done
    if [[ -n "${DEPENDENCY_PREFIX}" ]]; then
      arguments+=(
        "-DPoco_DIR=${package_prefix}/lib/cmake/Poco"
        "-DOpenSSL_DIR=${package_prefix}/lib/cmake/OpenSSL"
      )
    fi
  fi
  CPPMCP_EXPECT_EXAMPLES="${EXPECT_EXAMPLES}" \
    PACKAGE_TEST_BUILD_DIR="${package_build_dir}" \
    PACKAGE_BUILD_TYPE="${BUILD_TYPE}" \
    "${ROOT_DIR}/scripts/check_package.sh" "${arguments[@]}"
}

set_package_cmake_args() {
  PACKAGE_CMAKE_ARGS=("")
  PACKAGE_CMAKE_ARG_COUNT=0
  local argument
  for argument in "$@"; do
    PACKAGE_CMAKE_ARGS+=("${argument}")
    PACKAGE_CMAKE_ARG_COUNT=$((PACKAGE_CMAKE_ARG_COUNT + 1))
  done
}

verify_dependency_prefix() {
  local prefix="$1"
  [[ -f "${prefix}/lib/cmake/OpenSSL/OpenSSLConfig.cmake" ]] &&
    [[ -f "${prefix}/lib/cmake/Poco/PocoConfig.cmake" ]] &&
    [[ -f "${prefix}/lib/libcrypto.a" ]] &&
    [[ -f "${prefix}/lib/libPocoNet.a" ]]
}

use_dependency_prefix() {
  local prefix="$1"
  if ! verify_dependency_prefix "${prefix}"; then
    printf 'build_platform: incomplete dependency prefix %s\n' \
      "${prefix}" >&2
    exit 1
  fi
  DEPENDENCY_PREFIX="${prefix}"
  DEPENDENCY_ARGS=(
    "-DCMAKE_PREFIX_PATH=${DEPENDENCY_PREFIX}"
    "-DPoco_DIR=${DEPENDENCY_PREFIX}/lib/cmake/Poco"
    "-DOpenSSL_DIR=${DEPENDENCY_PREFIX}/lib/cmake/OpenSSL"
  )
}

prepare_target_dependencies() {
  local platform="$1"
  local architecture="$2"
  local prefix="${CPPMCP_DEPENDENCY_PREFIX:-}"
  if [[ -z "${prefix}" ]]; then
    case "${INSTALL_MISSING_POLICY}" in
      prompt)
        prefix="$(
          CPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG:-}" \
            ANDROID_NDK_HOME="${RESOLVED_ANDROID_NDK:-${ANDROID_NDK_HOME:-}}" \
            "${ROOT_DIR}/scripts/build_dependencies.sh" \
            "${platform}" "${architecture}"
        )"
        ;;
      install)
        prefix="$(
          CPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG:-}" \
            ANDROID_NDK_HOME="${RESOLVED_ANDROID_NDK:-${ANDROID_NDK_HOME:-}}" \
            "${ROOT_DIR}/scripts/build_dependencies.sh" \
            "${platform}" "${architecture}" --install-missing
        )"
        ;;
      fail)
        prefix="$(
          CPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG:-}" \
            ANDROID_NDK_HOME="${RESOLVED_ANDROID_NDK:-${ANDROID_NDK_HOME:-}}" \
            "${ROOT_DIR}/scripts/build_dependencies.sh" \
            "${platform}" "${architecture}" --no-install-missing
        )"
        ;;
    esac
  fi
  use_dependency_prefix "${prefix}"
}

set_component_arguments() {
  EXPECT_REFERENCE_SERVER=0
  case "${BUILD_COMPONENT}" in
    all)
      COMPONENT_ARGS=(
        -DCPPMCP_BUILD_PROFILE=all
      )
      EXPECT_EXAMPLES=1
      if [[ "${PLATFORM}" == "macos" || "${PLATFORM}" == "linux" ]]; then
        EXPECT_REFERENCE_SERVER=1
      fi
      VALIDATE_LIBRARY_PACKAGE=1
      ;;
    library)
      COMPONENT_ARGS=(
        -DCPPMCP_BUILD_PROFILE=library
      )
      EXPECT_EXAMPLES=0
      VALIDATE_LIBRARY_PACKAGE=1
      ;;
    examples)
      COMPONENT_ARGS=(
        -DCPPMCP_BUILD_PROFILE=examples
      )
      EXPECT_EXAMPLES=1
      if [[ "${PLATFORM}" == "macos" || "${PLATFORM}" == "linux" ]]; then
        EXPECT_REFERENCE_SERVER=1
      fi
      VALIDATE_LIBRARY_PACKAGE=0
      ;;
  esac
}

validate_examples_package() {
  local package_prefix="$1"
  local suffix=""
  if [[ "${PLATFORM}" == "windows" ]]; then
    suffix=".exe"
  fi
  if [[ -f "${package_prefix}/lib/libPocoNet.a" ]]; then
    if [[ ! -f "${package_prefix}/lib/libPocoJSON.a" ]] ||
      [[ ! -f \
        "${package_prefix}/lib/cmake/Poco/PocoJSONConfig.cmake" ]]; then
      printf 'build_platform: packaged POCO JSON dependency is missing.\n' >&2
      return 1
    fi
    if grep -R -q "find_dependency(Poco" \
      "${package_prefix}/lib/cmake/Poco"; then
      printf 'build_platform: packaged POCO metadata is not relocatable.\n' >&2
      return 1
    fi
  fi
  local executable
  for executable in \
    notes_server console_client math3d_server math3d_client; do
    if [[ ! -f "${package_prefix}/bin/${executable}${suffix}" ]]; then
      printf 'build_platform: missing example executable %s\n' \
        "${package_prefix}/bin/${executable}${suffix}" >&2
      return 1
    fi
  done
  if [[ "${EXPECT_REFERENCE_SERVER}" == "1" &&
        ! -f "${package_prefix}/bin/mcp_bash_server${suffix}" ]]; then
    printf 'build_platform: missing reference server %s\n' \
      "${package_prefix}/bin/mcp_bash_server${suffix}" >&2
    return 1
  fi
  if ! cmp -s \
    "${ROOT_DIR}/examples/math3d/server/mcpfolder/praveen.jpeg" \
    "${package_prefix}/bin/mcpfolder/praveen.jpeg"; then
    printf 'build_platform: bundled 3D math JPEG is missing or stale.\n' >&2
    return 1
  fi
}

prepare_zig_profile() {
  local system_name="$1"
  local target="$2"
  local wrapper_suffix="sh"
  if [[ "$(host_platform)" == "windows" ]]; then
    wrapper_suffix="cmd"
  fi

  ZIG_ARCHIVER="${ROOT_DIR}/cmake/toolchains/zig-ar.${wrapper_suffix}"
  ZIG_RANLIB="${ROOT_DIR}/cmake/toolchains/zig-ranlib.${wrapper_suffix}"
  ZIG_PROFILE="kind=zig;target=${target};system=${system_name};features=full"
  ZIG_PROFILE+=";zig=${RESOLVED_ZIG};zig_version=$("${RESOLVED_ZIG}" version)"
  ZIG_PROFILE+=";toolchain=$(file_fingerprint "${ROOT_DIR}/cmake/toolchains/zig.cmake")"
  ZIG_PROFILE+=";archiver=$(file_fingerprint "${ZIG_ARCHIVER}")"
  ZIG_PROFILE+=";ranlib=$(file_fingerprint "${ZIG_RANLIB}")"
}

case "${PLATFORM}" in
  macos)
    MACOS_ARCH="${CPPMCP_MACOS_ARCH:-$(host_architecture)}"
    set_package_cmake_args
    RUN_PACKAGE_CONSUMER=0
    if [[ "$(host_platform)" == "macos" &&
          "${MACOS_ARCH}" == "$(host_architecture)" ]]; then
      ensure_macos_compiler
      ensure_native_desktop_dependencies
      set_component_arguments
      [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]] && RUN_PACKAGE_CONSUMER=1
      set_package_cmake_args \
        "-DCMAKE_OSX_ARCHITECTURES=$(
          [[ "${MACOS_ARCH}" == "x64" ]] && printf 'x86_64' || printf 'arm64'
        )"
      configure_target \
        "kind=native;arch=${MACOS_ARCH};features=full;cxx=${CXX:-default}" \
        "" "" \
        "-DCMAKE_OSX_ARCHITECTURES=$(
          [[ "${MACOS_ARCH}" == "x64" ]] && printf 'x86_64' || printf 'arm64'
        )" \
        "${COMPONENT_ARGS[@]}"
    elif [[ "$(host_platform)" == "macos" ]]; then
      ensure_macos_compiler
      set_component_arguments
      prepare_target_dependencies macos "${MACOS_ARCH}"
      set_package_cmake_args \
        "-DCMAKE_OSX_ARCHITECTURES=$(
          [[ "${MACOS_ARCH}" == "x64" ]] && printf 'x86_64' || printf 'arm64'
        )"
      configure_target \
        "kind=apple-cross;arch=${MACOS_ARCH};features=full;cxx=${CXX:-default}" \
        "" "" \
        "-DCMAKE_OSX_ARCHITECTURES=$(
          [[ "${MACOS_ARCH}" == "x64" ]] && printf 'x86_64' || printf 'arm64'
        )" \
        "${DEPENDENCY_ARGS[@]}" \
        "${COMPONENT_ARGS[@]}"
    else
      ensure_zig
      set_component_arguments
      case "${MACOS_ARCH}" in
        x64)
          ZIG_TARGET="x86_64-macos"
          ;;
        arm64)
          ZIG_TARGET="aarch64-macos"
          ;;
        *)
          printf 'build_platform: unsupported macOS architecture %s\n' \
            "${MACOS_ARCH}" >&2
          exit 2
          ;;
      esac
      prepare_zig_profile Darwin "${ZIG_TARGET}"
      prepare_target_dependencies macos "${MACOS_ARCH}"
      configure_target \
        "${ZIG_PROFILE}" \
        "${ZIG_ARCHIVER}" "" \
        -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/toolchains/zig.cmake" \
        -DCPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG}" \
        -DCPPMCP_ZIG_TARGET="${ZIG_TARGET}" \
        -DCPPMCP_ZIG_SYSTEM_NAME=Darwin \
        "${DEPENDENCY_ARGS[@]}" \
        "${COMPONENT_ARGS[@]}"
      set_package_cmake_args \
        "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake" \
        "-DCPPMCP_ZIG_EXECUTABLE=${RESOLVED_ZIG}" \
        "-DCPPMCP_ZIG_TARGET=${ZIG_TARGET}" \
        -DCPPMCP_ZIG_SYSTEM_NAME=Darwin
    fi
    build_target
    if [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]]; then
      validate_package "${INSTALL_STAGING_DIR}"
    else
      validate_examples_package "${INSTALL_STAGING_DIR}"
    fi
    publish_package
    ;;

  linux)
    LINUX_ARCH="${CPPMCP_LINUX_ARCH:-$(host_architecture)}"
    set_package_cmake_args
    RUN_PACKAGE_CONSUMER=0
    if [[ "$(host_platform)" == "linux" &&
          "${LINUX_ARCH}" == "$(host_architecture)" ]]; then
      ensure_native_linux_compiler
      ensure_native_desktop_dependencies
      set_component_arguments
      [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]] && RUN_PACKAGE_CONSUMER=1
      configure_target \
        "kind=native;arch=${LINUX_ARCH};features=full;cxx=${CXX:-default}" \
        "" "" \
        "${COMPONENT_ARGS[@]}"
    else
      ensure_zig
      set_component_arguments
      case "${LINUX_ARCH}" in
        x64)
          ZIG_TARGET="x86_64-linux-gnu"
          ;;
        arm64)
          ZIG_TARGET="aarch64-linux-gnu"
          ;;
        *)
          printf 'build_platform: unsupported Linux architecture %s\n' \
            "${LINUX_ARCH}" >&2
          exit 2
          ;;
      esac
      prepare_zig_profile Linux "${ZIG_TARGET}"
      prepare_target_dependencies linux "${LINUX_ARCH}"
      configure_target \
        "${ZIG_PROFILE}" \
        "${ZIG_ARCHIVER}" "" \
        -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/toolchains/zig.cmake" \
        -DCPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG}" \
        -DCPPMCP_ZIG_TARGET="${ZIG_TARGET}" \
        "${DEPENDENCY_ARGS[@]}" \
        "${COMPONENT_ARGS[@]}"
      set_package_cmake_args \
        "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake" \
        "-DCPPMCP_ZIG_EXECUTABLE=${RESOLVED_ZIG}" \
        "-DCPPMCP_ZIG_TARGET=${ZIG_TARGET}"
    fi
    build_target
    if [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]]; then
      validate_package "${INSTALL_STAGING_DIR}"
    else
      validate_examples_package "${INSTALL_STAGING_DIR}"
    fi
    publish_package
    ;;

  windows)
    if [[ "${CPPMCP_WINDOWS_ARCH:-x64}" != "x64" ]]; then
      printf 'build_platform: only Windows x64 is currently supported.\n' >&2
      exit 2
    fi
    ensure_zig
    set_component_arguments
    RUN_PACKAGE_CONSUMER=0
    set_package_cmake_args \
      "-DCMAKE_TOOLCHAIN_FILE=${ROOT_DIR}/cmake/toolchains/zig.cmake" \
      "-DCPPMCP_ZIG_EXECUTABLE=${RESOLVED_ZIG}" \
      -DCPPMCP_ZIG_TARGET=x86_64-windows-gnu \
      -DCPPMCP_ZIG_SYSTEM_NAME=Windows
    prepare_zig_profile Windows x86_64-windows-gnu
    prepare_target_dependencies windows x64
    configure_target \
      "${ZIG_PROFILE}" \
      "${ZIG_ARCHIVER}" "" \
      -DCMAKE_TOOLCHAIN_FILE="${ROOT_DIR}/cmake/toolchains/zig.cmake" \
      -DCPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG}" \
      -DCPPMCP_ZIG_TARGET=x86_64-windows-gnu \
      -DCPPMCP_ZIG_SYSTEM_NAME=Windows \
      "${DEPENDENCY_ARGS[@]}" \
      "${COMPONENT_ARGS[@]}"
    build_target
    if [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]]; then
      validate_package "${INSTALL_STAGING_DIR}"
    else
      validate_examples_package "${INSTALL_STAGING_DIR}"
    fi
    publish_package
    ;;

  aosp)
    ensure_android_ndk
    NDK_ROOT="${RESOLVED_ANDROID_NDK}"
    ANDROID_ABI="${ANDROID_ABI:-arm64-v8a}"
    ANDROID_PLATFORM="${ANDROID_PLATFORM:-android-24}"
    RUN_PACKAGE_CONSUMER=0
    set_package_cmake_args \
      "-DCMAKE_TOOLCHAIN_FILE=${NDK_ROOT}/build/cmake/android.toolchain.cmake" \
      "-DANDROID_ABI=${ANDROID_ABI}" \
      "-DANDROID_PLATFORM=${ANDROID_PLATFORM}"
    ANDROID_PROFILE="kind=android;abi=${ANDROID_ABI};api=${ANDROID_PLATFORM}"
    ANDROID_PROFILE+=";ndk=${NDK_ROOT}"
    ANDROID_PROFILE+=";toolchain=$(file_fingerprint "${NDK_ROOT}/build/cmake/android.toolchain.cmake")"
    prepare_target_dependencies aosp "${ANDROID_ABI}"
    set_component_arguments
    configure_target \
      "${ANDROID_PROFILE}" "" "${NDK_ROOT}/toolchains/llvm" \
      -DCMAKE_TOOLCHAIN_FILE="${NDK_ROOT}/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI="${ANDROID_ABI}" \
      -DANDROID_PLATFORM="${ANDROID_PLATFORM}" \
      "${DEPENDENCY_ARGS[@]}" \
      "${COMPONENT_ARGS[@]}"
    build_target
    if [[ "${VALIDATE_LIBRARY_PACKAGE}" == "1" ]]; then
      validate_package "${INSTALL_STAGING_DIR}"
    else
      validate_examples_package "${INSTALL_STAGING_DIR}"
    fi
    publish_package
    ;;

  *)
    printf 'build_platform: unsupported platform %s\n' "${PLATFORM}" >&2
    usage
    exit 2
    ;;
esac

printf 'build_platform: %s %s package installed in %s\n' \
  "${PLATFORM}" "${BUILD_TYPE}" "${INSTALL_PREFIX}"
