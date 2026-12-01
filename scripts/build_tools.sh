#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Shared build-tool discovery and optional installation helpers.
#
# Sourced (not executed) by build.sh, test.sh, and the scripts/ helpers. Reads
# the pinned dependency manifest, resolves/installs toolchains (CMake, Ninja,
# Zig, Android SDK/NDK), and honors INSTALL_MISSING_POLICY (prompt|install|fail)
# so callers share one consistent "install missing tool?" behavior.

BUILD_TOOLS_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INSTALL_MISSING_POLICY="${INSTALL_MISSING_POLICY:-prompt}"

dependency_value() {
  local result
  result="$(
    awk -v key="$1" '
    $0 ~ "^[[:space:]]*set\\(" key "([[:space:]]|$)" {
      assignment = $0
      while (assignment !~ /[)][[:space:]]*$/ && getline next_line) {
        assignment = assignment " " next_line
      }
      if (match(assignment, /"[^"]*"/)) {
        print substr(assignment, RSTART + 1, RLENGTH - 2)
        exit
      }
    }
  ' "${BUILD_TOOLS_ROOT}/cmake/CppMcpDependencies.cmake"
  )"
  if [[ -z "${result}" ]]; then
    printf 'build: dependency manifest is missing %s.\n' "$1" >&2
    return 1
  fi
  printf '%s\n' "${result}"
}

DEFAULT_ANDROID_NDK_VERSION="$(
  dependency_value CPPMCP_ANDROID_NDK_VERSION
)"
DEFAULT_ZIG_VERSION="$(
  dependency_value CPPMCP_ZIG_VERSION
)"

command_is_available() {
  command -v "$1" >/dev/null 2>&1
}

host_platform() {
  case "$(uname -s)" in
    Darwin)
      printf 'macos\n'
      ;;
    Linux)
      printf 'linux\n'
      ;;
    MINGW*|MSYS*|CYGWIN*)
      printf 'windows\n'
      ;;
    *)
      printf 'unknown\n'
      ;;
  esac
}

host_architecture() {
  case "$(uname -m)" in
    arm64|aarch64)
      printf 'arm64\n'
      ;;
    x86_64|amd64)
      printf 'x64\n'
      ;;
    *)
      uname -m
      ;;
  esac
}

normalize_shell_path() {
  local path="$1"
  if [[ -z "${path}" ]]; then
    printf '\n'
    return
  fi
  if [[ "$(host_platform)" == "windows" ]] &&
      command_is_available cygpath; then
    cygpath -u "${path}"
  else
    printf '%s\n' "${path}"
  fi
}

refresh_windows_tool_path() {
  [[ "$(host_platform)" == "windows" ]] || return 0
  local candidate
  local directory
  for candidate in \
    "${LOCALAPPDATA:-}/Microsoft/WinGet/Links" \
    "C:/Program Files/CMake/bin" \
    "C:/Strawberry/perl/bin" \
    "C:/Strawberry/c/bin" \
    "C:/Program Files (x86)/GnuWin32/bin"; do
    directory="$(normalize_shell_path "${candidate}")"
    [[ -d "${directory}" ]] || continue
    case ":${PATH}:" in
      *":${directory}:"*) ;;
      *) export PATH="${directory}:${PATH}" ;;
    esac
  done
}

file_fingerprint() {
  local path="$1"
  if [[ ! -f "${path}" ]]; then
    printf 'missing\n'
    return
  fi
  cksum "${path}" | awk '{printf "%s:%s\n", $1, $2}'
}

prepare_cmake_build_directory() {
  local build_dir="$1"
  local expected_profile="$2"
  local expected_archiver="${3:-}"
  local expected_compiler_root="${4:-}"
  local cache_file="${build_dir}/CMakeCache.txt"
  local profile_file="${build_dir}/.cppmcp-build-profile"
  local candidate
  local compiler_metadata
  local reset_reason=""

  [[ -f "${cache_file}" ]] || return 0

  if [[ ! -f "${profile_file}" ]] ||
      [[ "$(cat "${profile_file}")" != "${expected_profile}" ]]; then
    reset_reason="the target toolchain profile changed"
  fi

  compiler_metadata=""
  for candidate in \
    "${build_dir}"/CMakeFiles/*/CMakeCXXCompiler.cmake; do
    if [[ -f "${candidate}" ]]; then
      compiler_metadata="${candidate}"
      break
    fi
  done
  if [[ -z "${reset_reason}" && -n "${expected_archiver}" ]] &&
      { [[ -z "${compiler_metadata}" ]] ||
        ! grep -Fq \
          "$(basename "${expected_archiver}")" \
          "${compiler_metadata}"; }; then
    reset_reason="CMake cached a different target archiver"
  fi
  if [[ -z "${reset_reason}" && -n "${expected_compiler_root}" ]] &&
      { [[ -z "${compiler_metadata}" ]] ||
        ! grep -Fq "${expected_compiler_root}" "${compiler_metadata}"; }; then
    reset_reason="CMake cached a compiler from a different SDK"
  fi

  if [[ -n "${reset_reason}" ]]; then
    printf 'build: resetting %s because %s.\n' \
      "${build_dir}" "${reset_reason}"
    rm -rf "${build_dir}" "${build_dir}-package-consumer"
  fi
}

record_cmake_build_profile() {
  local build_dir="$1"
  local profile="$2"
  printf '%s\n' "${profile}" >"${build_dir}/.cppmcp-build-profile"
}

run_as_root() {
  if [[ "$(id -u 2>/dev/null || printf '1')" -eq 0 ]]; then
    "$@"
  elif command_is_available sudo; then
    sudo "$@"
  else
    printf 'build: root privileges are required to install build tools.\n' >&2
    return 1
  fi
}

installation_allowed() {
  local description="$1"
  case "${INSTALL_MISSING_POLICY}" in
    install)
      return 0
      ;;
    fail)
      return 1
      ;;
    prompt)
      if [[ ! -t 0 ]]; then
        return 1
      fi
      printf 'build: %s is missing. Install it now? [y/N] ' \
        "${description}" >&2
      local reply
      read -r reply
      [[ "${reply}" =~ ^[Yy]$ ]]
      ;;
    *)
      printf 'build: invalid missing-tool policy: %s\n' \
        "${INSTALL_MISSING_POLICY}" >&2
      return 1
      ;;
  esac
}

install_packages() {
  local description="$1"
  local brew_packages="$2"
  local apt_packages="$3"
  local dnf_packages="$4"
  local pacman_packages="$5"
  local winget_packages="${6:-}"

  if ! installation_allowed "${description}"; then
    printf 'build: install %s and run the command again.\n' "${description}" >&2
    printf 'build: rerun build.sh with --install-missing to approve installation.\n' >&2
    return 1
  fi

  if command_is_available brew && [[ -n "${brew_packages}" ]]; then
    # Package names are controlled by this script and intentionally split.
    # shellcheck disable=SC2086
    brew install ${brew_packages}
    return $?
  fi
  if command_is_available apt-get && [[ -n "${apt_packages}" ]]; then
    run_as_root apt-get update
    # shellcheck disable=SC2086
    run_as_root apt-get install -y ${apt_packages}
    return $?
  fi
  if command_is_available dnf && [[ -n "${dnf_packages}" ]]; then
    # shellcheck disable=SC2086
    run_as_root dnf install -y ${dnf_packages}
    return $?
  fi
  if command_is_available pacman && [[ -n "${pacman_packages}" ]]; then
    # shellcheck disable=SC2086
    pacman -S --needed --noconfirm ${pacman_packages}
    return $?
  fi
  if command_is_available winget && [[ -n "${winget_packages}" ]]; then
    local package
    for package in ${winget_packages}; do
      winget install --exact --id "${package}" \
        --accept-package-agreements --accept-source-agreements
    done
    refresh_windows_tool_path
    return 0
  fi

  printf 'build: no supported package manager can install %s.\n' \
    "${description}" >&2
  return 1
}

ensure_common_build_tools() {
  local missing=()
  command_is_available cmake || missing+=("cmake")
  if command_is_available ninja; then
    RESOLVED_NINJA="$(command -v ninja)"
  elif [[ -n "${CMAKE_MAKE_PROGRAM:-}" &&
          -x "${CMAKE_MAKE_PROGRAM}" ]]; then
    RESOLVED_NINJA="${CMAKE_MAKE_PROGRAM}"
  else
    local candidate
    local cmake_root
    candidate=""
    for cmake_root in \
      "${ANDROID_HOME:-${HOME}/Library/Android/sdk}/cmake" \
      "${ANDROID_SDK_ROOT:-${HOME}/Android/Sdk}/cmake"; do
      [[ -d "${cmake_root}" ]] || continue
      candidate="$(find "${cmake_root}" -path '*/bin/ninja' -type f |
        sort -V | tail -1)"
      [[ -n "${candidate}" ]] && break
    done
    if [[ -n "${candidate}" && -x "${candidate}" ]]; then
      RESOLVED_NINJA="${candidate}"
    else
      missing+=("ninja")
    fi
  fi
  if [[ "${#missing[@]}" -eq 0 ]]; then
    export RESOLVED_NINJA
    return 0
  fi
  install_packages \
    "CMake and Ninja" \
    "cmake ninja" \
    "cmake ninja-build" \
    "cmake ninja-build" \
    "cmake ninja" \
    "Kitware.CMake Ninja-build.Ninja"
  if ! command_is_available cmake || ! command_is_available ninja; then
    return 1
  fi
  RESOLVED_NINJA="$(command -v ninja)"
  export RESOLVED_NINJA
}

resolve_dependency_source_tools() {
  if ! command_is_available python3; then
    return 1
  fi
  if ! python3 -c \
    'import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)'; then
    return 1
  fi
  RESOLVED_PYTHON="$(command -v python3)"

  if [[ -n "${PERL:-}" ]] && command_is_available "${PERL}"; then
    RESOLVED_PERL="$(command -v "${PERL}")"
  elif command_is_available perl; then
    RESOLVED_PERL="$(command -v perl)"
  else
    return 1
  fi

  if [[ -n "${MAKE:-}" ]] && command_is_available "${MAKE}"; then
    RESOLVED_MAKE="$(command -v "${MAKE}")"
  elif command_is_available make; then
    RESOLVED_MAKE="$(command -v make)"
  elif command_is_available gmake; then
    RESOLVED_MAKE="$(command -v gmake)"
  else
    return 1
  fi

  export RESOLVED_PYTHON RESOLVED_PERL RESOLVED_MAKE
}

ensure_dependency_source_tools() {
  if resolve_dependency_source_tools; then
    return 0
  fi
  install_packages \
    "Python, Perl, and GNU Make for mandatory dependency builds" \
    "python perl make" \
    "python3 perl make" \
    "python3 perl make" \
    "python perl make" \
    "Python.Python.3.13 StrawberryPerl.StrawberryPerl GnuWin32.Make"
  refresh_windows_tool_path
  resolve_dependency_source_tools || {
    printf 'build: Python 3.10+, Perl, and GNU Make are required to build POCO/OpenSSL.\n' >&2
    printf 'build: set PERL and MAKE when they are installed outside PATH.\n' >&2
    return 1
  }
}

ensure_macos_compiler() {
  if command_is_available xcrun && xcrun --find clang++ >/dev/null 2>&1; then
    return 0
  fi
  if ! installation_allowed "the Xcode Command Line Tools"; then
    printf 'build: install the Xcode Command Line Tools with `xcode-select --install`.\n' >&2
    return 1
  fi
  xcode-select --install >/dev/null 2>&1 || true
  if command_is_available xcrun && xcrun --find clang++ >/dev/null 2>&1; then
    return 0
  fi
  printf 'build: finish the Xcode Command Line Tools installer, then retry.\n' >&2
  return 1
}

ensure_native_linux_compiler() {
  if command_is_available g++ || command_is_available clang++; then
    return 0
  fi
  install_packages \
    "a native Linux C++ compiler" \
    "llvm" \
    "build-essential" \
    "gcc-c++" \
    "base-devel"
  command_is_available g++ || command_is_available clang++
}

ensure_native_desktop_dependencies() {
  case "$(host_platform)" in
    macos)
      local missing=()
      brew list poco >/dev/null 2>&1 || missing+=("poco")
      brew list openssl@3 >/dev/null 2>&1 || missing+=("openssl@3")
      if [[ "${#missing[@]}" -eq 0 ]]; then
        return 0
      fi
      install_packages \
        "POCO and OpenSSL" \
        "poco openssl@3" \
        "" \
        "" \
        ""
      ;;
    linux)
      if command_is_available pkg-config &&
          pkg-config --exists openssl PocoNet PocoNetSSL 2>/dev/null; then
        return 0
      fi
      install_packages \
        "POCO and OpenSSL development packages" \
        "" \
        "libpoco-dev libssl-dev pkg-config" \
        "poco-devel openssl-devel pkgconf-pkg-config" \
        "poco openssl pkgconf"
      ;;
  esac
}

resolve_zig() {
  local explicit_zig=0
  local resolved_version=""
  if [[ -n "${ZIG:-}" && -x "${ZIG}" ]]; then
    RESOLVED_ZIG="${ZIG}"
    explicit_zig=1
  elif command_is_available zig; then
    RESOLVED_ZIG="$(command -v zig)"
  else
    return 1
  fi
  if [[ "${explicit_zig}" != "1" ]]; then
    resolved_version="$("${RESOLVED_ZIG}" version 2>/dev/null || true)"
    if [[ "${resolved_version}" != "${DEFAULT_ZIG_VERSION}" ]]; then
      return 1
    fi
  fi
  export RESOLVED_ZIG
  export CPPMCP_ZIG_EXECUTABLE="${RESOLVED_ZIG}"
  case ":${PATH}:" in
    *":$(dirname "${RESOLVED_ZIG}"):"*) ;;
    *) export PATH="$(dirname "${RESOLVED_ZIG}"):${PATH}" ;;
  esac
  return 0
}

ensure_zig() {
  if resolve_zig; then
    return 0
  fi
  if ! installation_allowed "the Zig cross compiler"; then
    printf 'build: install Zig %s or set ZIG to an explicit executable path.\n' \
      "${DEFAULT_ZIG_VERSION}" >&2
    return 1
  fi
  if command_is_available python3; then
    ZIG="$(python3 "${BUILD_TOOLS_ROOT}/scripts/install_zig.py")"
    ZIG="$(normalize_shell_path "${ZIG}")"
  else
    printf 'build: Python 3.10+ is required to install Zig automatically.\n' >&2
    return 1
  fi
  resolve_zig
}

find_sdkmanager() {
  if command_is_available sdkmanager; then
    command -v sdkmanager
    return 0
  fi
  local candidate
  for candidate in \
    "${ANDROID_HOME:-}/cmdline-tools/latest/bin/sdkmanager" \
    "${ANDROID_HOME:-}/cmdline-tools/latest/bin/sdkmanager.bat" \
    "${ANDROID_SDK_ROOT:-}/cmdline-tools/latest/bin/sdkmanager" \
    "${ANDROID_SDK_ROOT:-}/cmdline-tools/latest/bin/sdkmanager.bat" \
    "${HOME}/Library/Android/sdk/cmdline-tools/latest/bin/sdkmanager" \
    "${HOME}/Library/Android/sdk/cmdline-tools/latest/bin/sdkmanager.bat" \
    "${HOME}/Android/Sdk/cmdline-tools/latest/bin/sdkmanager" \
    "${HOME}/Android/Sdk/cmdline-tools/latest/bin/sdkmanager.bat" \
    "${LOCALAPPDATA:-}/Android/Sdk/cmdline-tools/latest/bin/sdkmanager.bat"; do
    candidate="$(normalize_shell_path "${candidate}")"
    if [[ -f "${candidate}" && ( -x "${candidate}" || "${candidate}" == *.bat ) ]]; then
      printf '%s\n' "${candidate}"
      return 0
    fi
  done
  return 1
}

find_android_ndk() {
  local required_version
  required_version="${CPPMCP_ANDROID_NDK_VERSION:-${DEFAULT_ANDROID_NDK_VERSION}}"
  local candidate
  for candidate in \
    "${ANDROID_NDK_HOME:-}" \
    "${ANDROID_NDK_ROOT:-}" \
    "${ANDROID_HOME:-}/ndk/${required_version}" \
    "${ANDROID_SDK_ROOT:-}/ndk/${required_version}" \
    "${HOME}/Library/Android/sdk/ndk/${required_version}" \
    "${HOME}/Android/Sdk/ndk/${required_version}" \
    "${LOCALAPPDATA:-}/Android/Sdk/ndk/${required_version}"; do
    candidate="$(normalize_shell_path "${candidate}")"
    if [[ -n "${candidate}" &&
          -f "${candidate}/build/cmake/android.toolchain.cmake" ]]; then
      RESOLVED_ANDROID_NDK="${candidate}"
      export RESOLVED_ANDROID_NDK
      return 0
    fi
  done
  return 1
}

ensure_android_ndk() {
  if find_android_ndk; then
    return 0
  fi

  local sdkmanager
  sdkmanager="$(find_sdkmanager || true)"
  if [[ -z "${sdkmanager}" ]]; then
    if ! installation_allowed "the Android command-line tools"; then
      printf 'build: install Android command-line tools and set ANDROID_HOME.\n' >&2
      return 1
    fi
    if command_is_available python3; then
      sdkmanager="$(python3 "${BUILD_TOOLS_ROOT}/scripts/install_android_tools.py")"
      sdkmanager="$(normalize_shell_path "${sdkmanager}")"
    elif command_is_available brew; then
      brew install --cask android-commandlinetools
      sdkmanager="$(find_sdkmanager || true)"
    else
      printf 'build: Python 3.10+ is required to install Android command-line tools automatically.\n' >&2
      return 1
    fi
  fi
  if [[ -z "${sdkmanager}" ]]; then
    printf 'build: install Android command-line tools and set ANDROID_HOME.\n' >&2
    return 1
  fi
  if ! installation_allowed \
      "Android NDK ${CPPMCP_ANDROID_NDK_VERSION:-${DEFAULT_ANDROID_NDK_VERSION}}"; then
    printf 'build: run `%s \"ndk;%s\"` and retry.\n' \
      "${sdkmanager}" "${CPPMCP_ANDROID_NDK_VERSION:-${DEFAULT_ANDROID_NDK_VERSION}}" >&2
    return 1
  fi
  local sdk_root
  sdk_root="$(cd "$(dirname "${sdkmanager}")/../../.." && pwd)"
  export ANDROID_SDK_ROOT="${sdk_root}"
  yes | "${sdkmanager}" --sdk_root="${sdk_root}" --licenses >/dev/null 2>&1 || true
  "${sdkmanager}" --sdk_root="${sdk_root}" \
    "ndk;${CPPMCP_ANDROID_NDK_VERSION:-${DEFAULT_ANDROID_NDK_VERSION}}"
  find_android_ndk
}
