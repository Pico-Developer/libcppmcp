#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

# Shared LLVM tool discovery and optional installation for style checks.

INSTALL_MISSING_POLICY="${INSTALL_MISSING_POLICY:-prompt}"

command_is_available() {
  command -v "$1" >/dev/null 2>&1
}

run_as_root() {
  if [[ "$(id -u)" -eq 0 ]]; then
    "$@"
  elif command_is_available sudo; then
    sudo "$@"
  else
    printf 'check_style: ERROR: root privileges are required to install tools.\n' >&2
    return 1
  fi
}

install_clang_tools() {
  if [[ "$(uname -s)" == "Darwin" ]] && command_is_available brew; then
    brew list llvm >/dev/null 2>&1 && brew reinstall llvm || brew install llvm
    return $?
  fi
  if command_is_available apt-get; then
    run_as_root apt-get update &&
      run_as_root apt-get install -y clang-format clang-tidy clang-tools
    return $?
  fi
  if command_is_available dnf; then
    run_as_root dnf install -y clang-tools-extra
    return $?
  fi
  printf 'check_style: ERROR: no supported package manager found.\n' >&2
  return 1
}

offer_clang_tools_install() {
  local missing_tool="$1"
  printf 'check_style: %s not found.\n' "${missing_tool}" >&2
  case "${INSTALL_MISSING_POLICY}" in
    install) ;;
    fail)
      printf 'check_style: ERROR: required LLVM tooling is missing.\n' >&2
      return 1
      ;;
    prompt)
      if [[ ! -t 0 ]]; then
        printf 'check_style: ERROR: rerun with --install-missing to install LLVM tooling.\n' >&2
        return 1
      fi
      printf 'check_style: install the required LLVM tooling and retry? [y/N] ' >&2
      local reply
      if ! read -r reply || [[ ! "${reply}" =~ ^[Yy] ]]; then
        printf 'check_style: ERROR: required LLVM tooling is missing.\n' >&2
        return 1
      fi
      ;;
    *)
      printf 'check_style: ERROR: invalid missing-tool policy: %s.\n' \
        "${INSTALL_MISSING_POLICY}" >&2
      return 1
      ;;
  esac
  install_clang_tools
}

resolve_tool() {
  local output_name="$1"
  shift
  local candidate
  for candidate in "$@"; do
    if command_is_available "${candidate}"; then
      printf -v "${output_name}" '%s' "$(command -v "${candidate}")"
      return 0
    fi
  done
  return 1
}

resolve_clang_format() {
  local candidates=()
  [[ -n "${CLANG_FORMAT:-}" ]] && candidates+=("${CLANG_FORMAT}")
  candidates+=(
    clang-format clang-format-22 clang-format-21 clang-format-20
    clang-format-19 clang-format-18 clang-format-17
    /opt/homebrew/opt/llvm/bin/clang-format
    /usr/local/opt/llvm/bin/clang-format
  )
  resolve_tool RESOLVED_CLANG_FORMAT "${candidates[@]}"
}

resolve_clang_tidy() {
  local candidates=()
  [[ -n "${CLANG_TIDY:-}" ]] && candidates+=("${CLANG_TIDY}")
  candidates+=(
    clang-tidy clang-tidy-22 clang-tidy-21 clang-tidy-20
    clang-tidy-19 clang-tidy-18 clang-tidy-17
    /opt/homebrew/opt/llvm/bin/clang-tidy
    /usr/local/opt/llvm/bin/clang-tidy
  )
  resolve_tool RESOLVED_CLANG_TIDY "${candidates[@]}"
}

resolve_run_clang_tidy() {
  local tidy_dir
  tidy_dir="$(cd "$(dirname "${RESOLVED_CLANG_TIDY}")" && pwd)"
  local candidates=()
  [[ -n "${RUN_CLANG_TIDY:-}" ]] && candidates+=("${RUN_CLANG_TIDY}")
  candidates+=(
    "${tidy_dir}/run-clang-tidy"
    "${tidy_dir}/run-clang-tidy.py"
    run-clang-tidy run-clang-tidy.py
    /opt/homebrew/opt/llvm/bin/run-clang-tidy
    /usr/local/opt/llvm/bin/run-clang-tidy
  )
  if resolve_tool RESOLVED_RUN_CLANG_TIDY "${candidates[@]}"; then
    return 0
  fi
  local candidate
  for candidate in \
    /usr/lib/llvm-*/share/clang/run-clang-tidy \
    /usr/lib/llvm-*/share/clang/run-clang-tidy.py \
    /usr/share/clang/run-clang-tidy \
    /usr/share/clang/run-clang-tidy.py; do
    if [[ -x "${candidate}" ]]; then
      RESOLVED_RUN_CLANG_TIDY="${candidate}"
      return 0
    fi
  done
  return 1
}

resolve_clang_apply_replacements() {
  local tidy_dir
  tidy_dir="$(cd "$(dirname "${RESOLVED_CLANG_TIDY}")" && pwd)"
  local candidates=()
  [[ -n "${CLANG_APPLY_REPLACEMENTS:-}" ]] &&
    candidates+=("${CLANG_APPLY_REPLACEMENTS}")
  candidates+=(
    "${tidy_dir}/clang-apply-replacements"
    clang-apply-replacements
    clang-apply-replacements-22
    clang-apply-replacements-21
    clang-apply-replacements-20
    clang-apply-replacements-19
    clang-apply-replacements-18
    clang-apply-replacements-17
    /opt/homebrew/opt/llvm/bin/clang-apply-replacements
    /usr/local/opt/llvm/bin/clang-apply-replacements
  )
  if resolve_tool RESOLVED_CLANG_APPLY_REPLACEMENTS "${candidates[@]}"; then
    return 0
  fi
  local candidate
  for candidate in \
    /usr/lib/llvm-*/bin/clang-apply-replacements \
    /usr/bin/clang-apply-replacements-*; do
    if [[ -x "${candidate}" ]]; then
      RESOLVED_CLANG_APPLY_REPLACEMENTS="${candidate}"
      return 0
    fi
  done
  return 1
}
