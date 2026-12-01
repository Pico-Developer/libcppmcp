#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Verifies that an installed CppMcp prefix is usable from a clean downstream
# CMake project through find_package(CppMcp CONFIG REQUIRED).
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PACKAGE_PREFIX="${1:-${ROOT_DIR}/out}"
BUILD_DIR="${PACKAGE_TEST_BUILD_DIR:-${ROOT_DIR}/build/package-consumer}"
PACKAGE_BUILD_TYPE="${PACKAGE_BUILD_TYPE:-Release}"
RUN_CONSUMER=1
CMAKE_ARGS=("")
CMAKE_ARG_COUNT=0
NINJA_EXECUTABLE="${RESOLVED_NINJA:-${CMAKE_MAKE_PROGRAM:-}}"
if [[ -z "${NINJA_EXECUTABLE}" ]] && command -v ninja >/dev/null 2>&1; then
  NINJA_EXECUTABLE="$(command -v ninja)"
fi
if [[ -z "${NINJA_EXECUTABLE}" || ! -x "${NINJA_EXECUTABLE}" ]]; then
  printf 'check_package: Ninja is required for package validation.\n' >&2
  exit 1
fi

shift $(( $# > 0 ? 1 : 0 ))
while [[ $# -gt 0 ]]; do
  case "$1" in
    --no-run)
      RUN_CONSUMER=0
      shift
      ;;
    --)
      shift
      CMAKE_ARGS=("" "$@")
      CMAKE_ARG_COUNT=$#
      break
      ;;
    *)
      printf 'check_package: unknown option %s\n' "$1" >&2
      exit 2
      ;;
  esac
done

if [[ "${PACKAGE_PREFIX}" != /* ]]; then
  PACKAGE_PREFIX="${PWD}/${PACKAGE_PREFIX}"
fi

if [[ ! -f "${PACKAGE_PREFIX}/lib/cmake/CppMcp/CppMcpConfig.cmake" ]]; then
  printf 'check_package: missing CppMcpConfig.cmake under %s\n' \
    "${PACKAGE_PREFIX}" >&2
  exit 1
fi
if [[ ! -f "${PACKAGE_PREFIX}/share/licenses/CppMcp/LICENSE" ]]; then
  printf 'check_package: missing installed Apache 2.0 license under %s\n' \
    "${PACKAGE_PREFIX}" >&2
  exit 1
fi
if ! cmp -s "${ROOT_DIR}/LICENSE" \
    "${PACKAGE_PREFIX}/share/licenses/CppMcp/LICENSE"; then
  printf 'check_package: installed license differs from repository LICENSE.\n' \
    >&2
  exit 1
fi
if [[ ! -f "${PACKAGE_PREFIX}/share/doc/CppMcp/CONTRIBUTOR" ]]; then
  printf 'check_package: missing installed contributor record under %s\n' \
    "${PACKAGE_PREFIX}" >&2
  exit 1
fi
if ! cmp -s "${ROOT_DIR}/CONTRIBUTOR" \
    "${PACKAGE_PREFIX}/share/doc/CppMcp/CONTRIBUTOR"; then
  printf 'check_package: installed contributor record differs from repository CONTRIBUTOR.\n' \
    >&2
  exit 1
fi
if ! cmp -s "${ROOT_DIR}/THIRD_PARTY_NOTICES.md" \
    "${PACKAGE_PREFIX}/share/doc/CppMcp/THIRD_PARTY_NOTICES.md"; then
  printf 'check_package: installed third-party notices are missing or stale.\n' \
    >&2
  exit 1
fi
if ! cmp -s "${ROOT_DIR}/third_party/jsoncons/LICENSE" \
    "${PACKAGE_PREFIX}/share/licenses/CppMcp/third_party/jsoncons/LICENSE"; then
  printf 'check_package: installed jsoncons license is missing or stale.\n' >&2
  exit 1
fi
if [[ -d "${PACKAGE_PREFIX}/include/jsoncons" ||
      -d "${PACKAGE_PREFIX}/include/jsoncons_ext" ||
      -d "${PACKAGE_PREFIX}/share/cmake/jsoncons" ]]; then
  printf 'check_package: private jsoncons headers or CMake metadata leaked into package.\n' >&2
  exit 1
fi
if grep -R -q "jsoncons" "${PACKAGE_PREFIX}/lib/cmake/CppMcp"; then
  printf 'check_package: installed CppMcp target still exposes jsoncons.\n' >&2
  exit 1
fi
if [[ -f "${PACKAGE_PREFIX}/lib/libPocoNet.a" ]]; then
  if [[ ! -f "${PACKAGE_PREFIX}/lib/libPocoJSON.a" ]] ||
    [[ ! -f \
      "${PACKAGE_PREFIX}/lib/cmake/Poco/PocoJSONConfig.cmake" ]]; then
    printf 'check_package: packaged POCO JSON dependency is missing.\n' >&2
    exit 1
  fi
  if [[ ! -f \
    "${PACKAGE_PREFIX}/share/licenses/CppMcp/third_party/poco/LICENSE" ]] ||
    [[ ! -f \
      "${PACKAGE_PREFIX}/share/licenses/CppMcp/third_party/poco/BUNDLED_LICENSES.md" ]]; then
    printf 'check_package: packaged POCO licenses are missing.\n' >&2
    exit 1
  fi
fi
if [[ -f "${PACKAGE_PREFIX}/lib/libcrypto.a" ]] &&
  [[ ! -f \
    "${PACKAGE_PREFIX}/share/licenses/CppMcp/third_party/openssl/LICENSE.txt" ]]; then
  printf 'check_package: packaged OpenSSL license is missing.\n' >&2
  exit 1
fi
if [[ "${CPPMCP_EXPECT_EXAMPLES:-0}" == "1" ]]; then
  MATH3D_SERVER="${PACKAGE_PREFIX}/bin/math3d_server"
  MATH3D_CLIENT="${PACKAGE_PREFIX}/bin/math3d_client"
  if [[ -f "${MATH3D_SERVER}.exe" ]]; then
    MATH3D_SERVER="${MATH3D_SERVER}.exe"
  fi
  if [[ -f "${MATH3D_CLIENT}.exe" ]]; then
    MATH3D_CLIENT="${MATH3D_CLIENT}.exe"
  fi
  if [[ ! -f "${MATH3D_SERVER}" || ! -f "${MATH3D_CLIENT}" ]]; then
    printf 'check_package: 3D math example executables are missing.\n' >&2
    exit 1
  fi
  if ! cmp -s \
    "${ROOT_DIR}/examples/math3d/server/mcpfolder/praveen.jpeg" \
    "${PACKAGE_PREFIX}/bin/mcpfolder/praveen.jpeg"; then
    printf 'check_package: bundled 3D math JPEG is missing or stale.\n' >&2
    exit 1
  fi
fi

rm -rf "${BUILD_DIR}"
CONFIGURE_ARGS=(
  -S "${ROOT_DIR}/tests/cpp/package_consumer"
  -B "${BUILD_DIR}"
  -G Ninja
  "-DCMAKE_MAKE_PROGRAM=${NINJA_EXECUTABLE}"
  -DCMAKE_BUILD_TYPE="${PACKAGE_BUILD_TYPE}"
  -DCMAKE_PREFIX_PATH="${PACKAGE_PREFIX}"
  "-DCppMcp_DIR=${PACKAGE_PREFIX}/lib/cmake/CppMcp"
)
if [[ "${CMAKE_ARG_COUNT}" -gt 0 ]]; then
  index=1
  while [[ "${index}" -le "${CMAKE_ARG_COUNT}" ]]; do
    CONFIGURE_ARGS+=("${CMAKE_ARGS[${index}]}")
    index=$((index + 1))
  done
fi
cmake "${CONFIGURE_ARGS[@]}"
cmake --build "${BUILD_DIR}" --parallel
if [[ "${RUN_CONSUMER}" == "1" ]]; then
  "${BUILD_DIR}/cppmcp_package_consumer"
fi

printf 'check_package: installed CMake package configures and links cleanly.\n'
