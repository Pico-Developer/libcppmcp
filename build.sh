#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Primary build + package entry point for the whole workspace.
#
# Builds one or more target platforms (host by default) in Release and/or Debug
# and installs each into out/<platform>/<arch>/<config>. Runs the style gate
# first unless --skip-style. Can build a narrowed component (library, examples,
# docs) and optionally install missing toolchains. Cross-target builds are
# delegated to scripts/build_platform.sh; shared helpers live in
# scripts/build_tools.sh. Run with --help for the full flag list.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_ROOT="${BUILD_ROOT:-${ROOT_DIR}/build/targets}"
OUT_DIR="${OUT_DIR:-${ROOT_DIR}/out}"

source "${ROOT_DIR}/scripts/build_tools.sh"

SELECTED_PLATFORMS=("")
SELECTED_PLATFORM_COUNT=0
BUILD_CONFIGURATIONS=(Release Debug)
BUILD_COMPONENT="all"
RUN_STYLE_CHECK=1
DRY_RUN=0
PLATFORM_ARGUMENT_SEEN=0
CONFIGURATION_ARGUMENT_SEEN=0
INSTALL_MISSING_POLICY="prompt"

usage() {
  cat <<'EOF'
Usage:
  ./build.sh [options] [platform ...]

Platforms:
  macos      Build macOS binaries.
  linux      Build Linux binaries.
  windows    Build Windows x64 binaries with Zig.
  aosp       Build Android/AOSP binaries with the Android NDK.
  host       Build only the current desktop host.
  all        Build every supported platform (default).

Options:
  --component all|library|examples|docs
  --config Release|Debug|all
  --release-only
  --debug-only
  --skip-style
  --install-missing
  --no-install-missing
  --dry-run
  -h, --help

Examples:
  ./build.sh
  ./build.sh --component library
  ./build.sh --component examples --release-only host
  ./build.sh --component docs
  ./build.sh --install-missing
  ./build.sh --no-install-missing linux
  ./build.sh linux windows
  ./build.sh --release-only macos aosp

Output:
  out/<platform>/<architecture>/<release|debug>/
  docs/doxygen/{user,contributor}/ for component all or docs

Components:
  all       Library, fixtures/tests, all examples, package validation, and
            Doxygen documentation. This is the default.
  library   CppMcp library/package only, plus clean package-consumer validation.
  examples  All portable examples plus the CppMcp library they link against.
            The bash-shell example is included on supported desktop POSIX.
  docs      Public and contributor Doxygen only. Platform/config options do not
            apply.

Missing-tool installation:
  By default, an interactive build asks before installing supported missing
  build, LLVM, SDK, or Doxygen tools. Use --install-missing to approve all
  supported installations without prompting, or --no-install-missing to fail
  immediately instead.

Architecture environment variables:
  CPPMCP_MACOS_ARCH=arm64|x64
  CPPMCP_LINUX_ARCH=arm64|x64
  CPPMCP_WINDOWS_ARCH=x64
  ANDROID_ABI=arm64-v8a|armeabi-v7a|x86|x86_64
EOF
}

append_platform() {
  local platform="$1"
  local existing
  for existing in "${SELECTED_PLATFORMS[@]}"; do
    [[ -n "${existing}" ]] || continue
    if [[ "${existing}" == "${platform}" ]]; then
      return
    fi
  done
  SELECTED_PLATFORMS+=("${platform}")
  SELECTED_PLATFORM_COUNT=$((SELECTED_PLATFORM_COUNT + 1))
}

append_all_platforms() {
  append_platform macos
  append_platform linux
  append_platform windows
  append_platform aosp
}

append_host_platform() {
  local platform
  platform="$(host_platform)"
  if [[ "${platform}" == "unknown" ]]; then
    printf 'build: unsupported host operating system: %s\n' "$(uname -s)" >&2
    exit 2
  fi
  append_platform "${platform}"
}

set_configurations() {
  case "$1" in
    Release|release)
      BUILD_CONFIGURATIONS=(Release)
      ;;
    Debug|debug)
      BUILD_CONFIGURATIONS=(Debug)
      ;;
    all|All|ALL)
      BUILD_CONFIGURATIONS=(Release Debug)
      ;;
    *)
      printf 'build: unknown configuration %s\n' "$1" >&2
      usage
      exit 2
      ;;
  esac
}

set_component() {
  case "$1" in
    all|library|examples|docs)
      BUILD_COMPONENT="$1"
      ;;
    *)
      printf 'build: unknown component %s\n' "$1" >&2
      usage
      exit 2
      ;;
  esac
}

parse_arguments() {
  while [[ $# -gt 0 ]]; do
    case "$1" in
      -h|--help)
        usage
        exit 0
        ;;
      --component)
        [[ $# -ge 2 ]] || {
          printf 'build: --component requires a value.\n' >&2
          exit 2
        }
        set_component "$2"
        shift 2
        ;;
      --component=*)
        set_component "${1#*=}"
        shift
        ;;
      --config)
        [[ $# -ge 2 ]] || {
          printf 'build: --config requires a value.\n' >&2
          exit 2
        }
        CONFIGURATION_ARGUMENT_SEEN=1
        set_configurations "$2"
        shift 2
        ;;
      --config=*)
        CONFIGURATION_ARGUMENT_SEEN=1
        set_configurations "${1#*=}"
        shift
        ;;
      --release-only)
        CONFIGURATION_ARGUMENT_SEEN=1
        BUILD_CONFIGURATIONS=(Release)
        shift
        ;;
      --debug-only)
        CONFIGURATION_ARGUMENT_SEEN=1
        BUILD_CONFIGURATIONS=(Debug)
        shift
        ;;
      --skip-style)
        RUN_STYLE_CHECK=0
        shift
        ;;
      --install-missing)
        INSTALL_MISSING_POLICY="install"
        shift
        ;;
      --no-install-missing)
        INSTALL_MISSING_POLICY="fail"
        shift
        ;;
      --dry-run)
        DRY_RUN=1
        shift
        ;;
      all)
        PLATFORM_ARGUMENT_SEEN=1
        append_all_platforms
        shift
        ;;
      host)
        PLATFORM_ARGUMENT_SEEN=1
        append_host_platform
        shift
        ;;
      macos|linux|windows|aosp)
        PLATFORM_ARGUMENT_SEEN=1
        append_platform "$1"
        shift
        ;;
      *)
        printf 'build: unknown platform or option %s\n' "$1" >&2
        usage
        exit 2
        ;;
    esac
  done
}

default_job_count() {
  if command_is_available sysctl; then
    sysctl -n hw.ncpu 2>/dev/null || printf '4'
  else
    getconf _NPROCESSORS_ONLN 2>/dev/null || printf '4'
  fi
}

platform_architecture() {
  case "$1" in
    macos)
      printf '%s\n' "${CPPMCP_MACOS_ARCH:-$(host_architecture)}"
      ;;
    linux)
      printf '%s\n' "${CPPMCP_LINUX_ARCH:-$(host_architecture)}"
      ;;
    windows)
      printf '%s\n' "${CPPMCP_WINDOWS_ARCH:-x64}"
      ;;
    aosp)
      printf '%s\n' "${ANDROID_ABI:-arm64-v8a}"
      ;;
  esac
}

print_summary() {
  case "${BUILD_COMPONENT}" in
    all)
      printf '\nAll build outputs are ready under %s\n' "${OUT_DIR}"
      ;;
    library)
      printf '\nLibrary packages are ready under %s\n' "${OUT_DIR}"
      ;;
    examples)
      printf '\nExample packages are ready under %s\n' "${OUT_DIR}"
      ;;
  esac
  local platform
  local architecture
  local configuration
  local configuration_lower
  for platform in "${SELECTED_PLATFORMS[@]}"; do
    [[ -n "${platform}" ]] || continue
    architecture="$(platform_architecture "${platform}")"
    for configuration in "${BUILD_CONFIGURATIONS[@]}"; do
      configuration_lower="$(
        printf '%s' "${configuration}" | tr '[:upper:]' '[:lower:]'
      )"
      printf '  %-8s %-11s %s\n' \
        "${platform}" "${configuration}" \
        "${OUT_DIR}/${platform}/${architecture}/${configuration_lower}"
    done
  done
  if [[ "${BUILD_COMPONENT}" == "all" ]]; then
    printf '  %-20s %s\n' \
      "Doxygen" "${ROOT_DIR}/docs/doxygen/{user,contributor}"
  fi
}

print_component_scope() {
  case "${BUILD_COMPONENT}" in
    all)
      printf 'Component scope: library, tests, examples, packages, and Doxygen\n'
      ;;
    library)
      printf 'Component scope: CppMcp library package only\n'
      ;;
    examples)
      printf 'Component scope: examples and their CppMcp library dependency\n'
      ;;
    docs)
      printf 'Component scope: public and contributor Doxygen only\n'
      ;;
  esac
}

run_with_install_policy() {
  local command="$1"
  shift
  case "${INSTALL_MISSING_POLICY}" in
    prompt)
      "${command}" "$@"
      ;;
    install)
      "${command}" --install-missing "$@"
      ;;
    fail)
      "${command}" --no-install-missing "$@"
      ;;
  esac
}

print_install_policy() {
  case "${INSTALL_MISSING_POLICY}" in
    prompt)
      printf 'Missing-tool policy: prompt before supported installations\n'
      ;;
    install)
      printf 'Missing-tool policy: install supported missing tools without prompting\n'
      ;;
    fail)
      printf 'Missing-tool policy: fail when a required tool is missing\n'
      ;;
  esac
}

parse_arguments "$@"
if [[ "${BUILD_COMPONENT}" == "docs" ]]; then
  if [[ "${PLATFORM_ARGUMENT_SEEN}" == "1" ||
        "${CONFIGURATION_ARGUMENT_SEEN}" == "1" ]]; then
    printf 'build: component docs does not accept platform or configuration selections.\n' >&2
    exit 2
  fi
  if [[ "${DRY_RUN}" == "1" ]]; then
    printf 'Build component: docs\n'
    print_component_scope
    print_install_policy
    printf 'Documentation output: %s\n' \
      "${ROOT_DIR}/docs/doxygen/{user,contributor}"
    exit 0
  fi
  printf 'Build component: docs\n'
  print_component_scope
  print_install_policy
  run_with_install_policy "${ROOT_DIR}/generate_doxygen.sh"
  exit 0
fi

if [[ "${SELECTED_PLATFORM_COUNT}" -eq 0 ]]; then
  append_all_platforms
fi

if [[ "${DRY_RUN}" != "1" ]]; then
  if [[ "${RUN_STYLE_CHECK}" == "1" ]]; then
    printf 'Running C++ style checks...\n'
    if ! run_with_install_policy "${ROOT_DIR}/check_style.sh" \
      --component "${BUILD_COMPONENT}"; then
      printf '\nBuild stopped because the C++ style gate failed.\n' >&2
      printf 'Run ./scripts/format.sh to apply available automatic fixes, then retry ./build.sh.\n' >&2
      printf 'Any diagnostics left by ./scripts/format.sh require a manual code change.\n' >&2
      exit 1
    fi
  fi

  JOBS="${JOBS:-$(default_job_count)}"
  export JOBS
fi

printf 'Build component: %s\n' "${BUILD_COMPONENT}"
print_component_scope
print_install_policy

for platform in "${SELECTED_PLATFORMS[@]}"; do
  [[ -n "${platform}" ]] || continue
  architecture="$(platform_architecture "${platform}")"
  for configuration in "${BUILD_CONFIGURATIONS[@]}"; do
    configuration_lower="$(
      printf '%s' "${configuration}" | tr '[:upper:]' '[:lower:]'
    )"
    build_dir="${BUILD_ROOT}/${platform}-${architecture}-${configuration_lower}"
    install_prefix="${OUT_DIR}/${platform}/${architecture}/${configuration_lower}"

    printf '\n=== %s %s (%s, component=%s) ===\n' \
      "${platform}" "${architecture}" "${configuration}" "${BUILD_COMPONENT}"
    if [[ "${DRY_RUN}" != "1" ]]; then
      case "${INSTALL_MISSING_POLICY}" in
        prompt)
          CPPMCP_BUILD_COMPONENT="${BUILD_COMPONENT}" \
            BUILD_TYPE="${configuration}" \
            BUILD_DIR="${build_dir}" \
            INSTALL_PREFIX="${install_prefix}" \
            "${ROOT_DIR}/scripts/build_platform.sh" "${platform}"
          ;;
        install)
          CPPMCP_BUILD_COMPONENT="${BUILD_COMPONENT}" \
            BUILD_TYPE="${configuration}" \
            BUILD_DIR="${build_dir}" \
            INSTALL_PREFIX="${install_prefix}" \
            "${ROOT_DIR}/scripts/build_platform.sh" \
            "${platform}" --install-missing
          ;;
        fail)
          CPPMCP_BUILD_COMPONENT="${BUILD_COMPONENT}" \
            BUILD_TYPE="${configuration}" \
            BUILD_DIR="${build_dir}" \
            INSTALL_PREFIX="${install_prefix}" \
            "${ROOT_DIR}/scripts/build_platform.sh" \
            "${platform}" --no-install-missing
          ;;
      esac
    fi
  done
done

if [[ "${DRY_RUN}" != "1" && "${BUILD_COMPONENT}" == "all" ]]; then
  run_with_install_policy "${ROOT_DIR}/generate_doxygen.sh"
fi

print_summary
