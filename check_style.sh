#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Strict C++ style and convention gate for this project.
#
#   1. clang-format --dry-run -Werror checks the selected first-party C++ scope
#      without modifying it.
#   2. LLVM's run-clang-tidy checks the selected translation units in parallel
#      using the project .clang-tidy configuration and a matching CMake
#      database.
#
# Missing tools, an incomplete compile database, or any diagnostic is fatal.
# By default, an interactive run offers to install missing LLVM tooling.
#
# Portable to bash 3.2 (macOS default): no mapfile/readarray or associative
# arrays.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "${ROOT_DIR}"

FIX_STYLE=0
INSTALL_MISSING_POLICY="prompt"
STYLE_COMPONENT="all"

usage() {
  cat <<'EOF'
Usage:
  ./check_style.sh [options]

Options:
  --component all|library|examples
             Select the source scope. Default: all.
  --fix      Apply clang-format and available clang-tidy fixes, then run the
             strict style gate.
  --install-missing
             Install supported missing LLVM tools without prompting.
  --no-install-missing
             Fail instead of prompting when LLVM tools are missing.
  -h, --help Show this help.

For normal development, run ./scripts/format.sh to invoke the fix workflow.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --fix)
      FIX_STYLE=1
      shift
      ;;
    --component)
      if [[ $# -lt 2 ]]; then
        printf 'check_style: ERROR: --component requires a value.\n' >&2
        exit 2
      fi
      STYLE_COMPONENT="$2"
      shift 2
      ;;
    --component=*)
      STYLE_COMPONENT="${1#*=}"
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
    -h|--help)
      usage
      exit 0
      ;;
    *)
      printf 'check_style: ERROR: unknown argument %s.\n' "$1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

case "$(uname -s)" in
  Darwin|Linux)
    SUPPORTS_BASH_EXAMPLE=1
    ;;
  *)
    SUPPORTS_BASH_EXAMPLE=0
    ;;
esac

SOURCE_DIRS=(libCppMcp)
case "${STYLE_COMPONENT}" in
  all)
    SOURCE_DIRS+=(tests/cpp tests/python)
    SOURCE_DIRS+=(
      examples/hello
      examples/hello_universe
      examples/console/client
      examples/math3d
      examples/notes/server
    )
    if [[ "${SUPPORTS_BASH_EXAMPLE}" == "1" ]]; then
      SOURCE_DIRS+=(examples/bash_shell/server)
    fi
    ;;
  library)
    ;;
  examples)
    SOURCE_DIRS+=(
      examples/hello
      examples/hello_universe
      examples/console/client
      examples/math3d
      examples/notes/server
    )
    if [[ "${SUPPORTS_BASH_EXAMPLE}" == "1" ]]; then
      SOURCE_DIRS+=(examples/bash_shell/server)
    fi
    ;;
  *)
    printf 'check_style: ERROR: unknown component %s.\n' \
      "${STYLE_COMPONENT}" >&2
    usage >&2
    exit 2
    ;;
esac

printf 'check_style: component %s; source scope: %s\n' \
  "${STYLE_COMPONENT}" "${SOURCE_DIRS[*]}"

# Populate FOUND_FILES with either all C++ files or translation units only.
FOUND_FILES=()
collect_files() {
  local file_kind="$1"  # "all" (sources + headers) or "tu" (sources only)
  local name_expr
  if [[ "${file_kind}" == "all" ]]; then
    name_expr=( -name '*.cpp' -o -name '*.cc' -o -name '*.h' -o -name '*.hpp' )
  else
    name_expr=( -name '*.cpp' -o -name '*.cc' )
  fi

  FOUND_FILES=()
  local file
  while IFS= read -r -d '' file; do
    if [[ "${file_kind}" == "tu" ]]; then
      if [[ "${file}" == "tests/cpp/package_consumer/main.cpp" ||
            "${file}" == *"/tests/cpp/package_consumer/main.cpp" ]]; then
        continue
      fi
      case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*)
          if [[ "${file}" == *"/Platform/ChildProcessPosix.cpp" ||
                "${file}" == *"/Platform/ChildProcessAndroid.cpp" ||
                "${file}" == *"/Platform/SecureRandomPosix.cpp" ||
                "${file}" == *"/Platform/StdinReaderPosix.cpp" ||
                "${file}" == *"/Platform/TimePosix.cpp" ]]; then
            continue
          fi
          ;;
        *)
          if [[ "${file}" == *"/Platform/ChildProcessWindows.cpp" ||
                "${file}" == *"/Platform/SecureRandomWindows.cpp" ||
                "${file}" == *"/Platform/StdinReaderWindows.cpp" ||
                "${file}" == *"/Platform/TimeWindows.cpp" ]]; then
            continue
          fi
          ;;
      esac
    fi
    FOUND_FILES+=("${file}")
  done < <(find "${SOURCE_DIRS[@]}" \
             \( -path '*/build/*' -o -path '*/out/*' \) -prune -o \
             \( "${name_expr[@]}" \) -print0)
}

source "${ROOT_DIR}/scripts/clang_tools.sh"

# ---------------------------------------------------------------------------
# 1. clang-format (mandatory)
# ---------------------------------------------------------------------------
if ! resolve_clang_format; then
  offer_clang_tools_install "clang-format" || exit 1
  resolve_clang_format || {
    printf 'check_style: ERROR: clang-format unavailable after installation.\n' >&2
    exit 1
  }
fi
CLANG_FORMAT="${RESOLVED_CLANG_FORMAT}"

collect_files all
if [[ "${#FOUND_FILES[@]}" -eq 0 ]]; then
  printf 'check_style: ERROR: no C++ files found under: %s\n' \
    "${SOURCE_DIRS[*]}" >&2
  exit 1
fi

if [[ "${FIX_STYLE}" == "1" ]]; then
  printf 'check_style: applying clang-format to %d file(s)...\n' \
    "${#FOUND_FILES[@]}"
  "${CLANG_FORMAT}" -i "${FOUND_FILES[@]}"
  printf 'check_style: clang-format fixes applied.\n'
else
  printf 'check_style: clang-format --dry-run -Werror on %d file(s)...\n' \
    "${#FOUND_FILES[@]}"
  if ! "${CLANG_FORMAT}" --dry-run -Werror "${FOUND_FILES[@]}"; then
    printf 'check_style: formatting failed. Run ./scripts/format.sh, then retry.\n' \
      >&2
    exit 1
  fi
  printf 'check_style: formatting OK.\n'
fi

# Headers are declaration-only. Implementations, including trivial/defaulted
# methods and compile-time variable definitions, belong in the matching source
# file. Struct/class/enum/namespace braces and aggregate member initializers are
# declarations and are intentionally allowed.
header_implementation_pattern='^[[:space:]]*(inline|consteval|constexpr)[[:space:]]|=[[:space:]]*(default|delete)[[:space:]]*;|\)[[:space:]]*(const[[:space:]]*)?(noexcept[[:space:]]*)?(override[[:space:]]*)?\{|\)[[:space:]]*:[^{;]*\{|^[[:space:]]*#define[[:space:]]'
if grep -R -n -E "${header_implementation_pattern}" \
    --include='*.h' --include='*.hpp' "${SOURCE_DIRS[@]}"; then
  printf 'check_style: ERROR: headers must contain declarations only.\n' >&2
  printf 'check_style: move definitions and implementations into a matching source file.\n' >&2
  exit 1
fi

# PIMPL implementation records represent class state, not passive aggregates.
# Requiring `class ...::Impl` keeps that state private so clang-tidy's
# PrivateMemberSuffix rule can enforce Google-style trailing underscores.
if grep -R -n -E '^struct [[:alnum:]_:]+::Impl[[:space:]]*\{' \
    --include='*.cpp' --include='*.cc' --include='*.h' --include='*.hpp' \
    "${SOURCE_DIRS[@]}"; then
  printf 'check_style: ERROR: PIMPL types must be classes with private state.\n' >&2
  printf 'check_style: use `class ...::Impl` and suffix its members with `_`.\n' >&2
  exit 1
fi

# ---------------------------------------------------------------------------
# 2. clang-tidy (mandatory and parallel)
# ---------------------------------------------------------------------------
if ! resolve_clang_tidy; then
  offer_clang_tools_install "clang-tidy" || exit 1
  resolve_clang_tidy || {
    printf 'check_style: ERROR: clang-tidy unavailable after installation.\n' >&2
    exit 1
  }
fi
CLANG_TIDY="${RESOLVED_CLANG_TIDY}"

if ! resolve_run_clang_tidy; then
  offer_clang_tools_install "run-clang-tidy parallel runner" || exit 1
  resolve_run_clang_tidy || {
    printf 'check_style: ERROR: run-clang-tidy unavailable after installation.\n' >&2
    exit 1
  }
fi
RUN_CLANG_TIDY="${RESOLVED_RUN_CLANG_TIDY}"

if ! command_is_available python3; then
  printf 'check_style: ERROR: python3 is required by run-clang-tidy.\n' >&2
  exit 1
fi

CLANG_APPLY_REPLACEMENTS=""
if [[ "${FIX_STYLE}" == "1" ]]; then
  if ! resolve_clang_apply_replacements; then
    offer_clang_tools_install "clang-apply-replacements" || exit 1
    resolve_clang_tidy || {
      printf 'check_style: ERROR: clang-tidy unavailable after installation.\n' >&2
      exit 1
    }
    resolve_clang_apply_replacements || {
      printf 'check_style: ERROR: clang-apply-replacements unavailable after installation.\n' >&2
      exit 1
    }
  fi
  CLANG_APPLY_REPLACEMENTS="${RESOLVED_CLANG_APPLY_REPLACEMENTS}"
fi

collect_files tu
if [[ "${#FOUND_FILES[@]}" -eq 0 ]]; then
  printf 'check_style: ERROR: no C++ translation units found.\n' >&2
  exit 1
fi

# Return success only when every first-party translation unit is represented in
# the compile database. Headers are analyzed through their including units.
compile_database_covers_sources() {
  local database_file="$1"
  python3 - "${database_file}" "${ROOT_DIR}" "${FOUND_FILES[@]}" <<'PY'
import json
import os
import sys

database_file, root_dir, *source_files = sys.argv[1:]
with open(database_file, encoding="utf-8") as database_stream:
    database = json.load(database_stream)

database_files = {
    os.path.realpath(os.path.join(entry["directory"], entry["file"]))
    for entry in database
}
expected_files = {
    os.path.realpath(os.path.join(root_dir, source_file))
    for source_file in source_files
}
missing_files = sorted(expected_files - database_files)
if missing_files:
    print("check_style: compile database is missing:", file=sys.stderr)
    for missing_file in missing_files:
        print(f"  {missing_file}", file=sys.stderr)
    sys.exit(1)
PY
}

configure_tidy_database() {
  local build_dir="$1"
  if ! command_is_available cmake; then
    printf 'check_style: ERROR: cmake is required to create compile_commands.json.\n' >&2
    return 1
  fi

  local tidy_dir
  tidy_dir="$(cd "$(dirname "${CLANG_TIDY}")" && pwd)"
  local cmake_args=(
    -S "${ROOT_DIR}"
    -B "${build_dir}"
    -DCMAKE_BUILD_TYPE=Debug
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    "-DCPPMCP_BUILD_PROFILE=${STYLE_COMPONENT}"
  )

  local c_compiler="${CLANG_TIDY_C_COMPILER:-${tidy_dir}/clang}"
  local cxx_compiler="${CLANG_TIDY_CXX_COMPILER:-${tidy_dir}/clang++}"
  if [[ -x "${c_compiler}" && -x "${cxx_compiler}" ]]; then
    cmake_args+=(
      -DCMAKE_C_COMPILER="${c_compiler}"
      -DCMAKE_CXX_COMPILER="${cxx_compiler}"
    )
  else
    printf 'check_style: WARNING: matching clang compilers not found beside %s.\n' \
      "${CLANG_TIDY}" >&2
    printf 'check_style: using CMake default compiler for the tidy database.\n' >&2
  fi

  printf 'check_style: configuring clang-tidy compile database in %s...\n' \
    "${build_dir}"
  cmake "${cmake_args[@]}"
}

if [[ -n "${COMPILE_COMMANDS_DIR:-}" ]]; then
  COMPILE_DB_DIR="${COMPILE_COMMANDS_DIR}"
  if [[ ! -f "${COMPILE_DB_DIR}/compile_commands.json" ]]; then
    printf 'check_style: ERROR: no compile_commands.json in %s.\n' \
      "${COMPILE_DB_DIR}" >&2
    exit 1
  fi
else
  COMPILE_DB_DIR="${ROOT_DIR}/build/tidy-${STYLE_COMPONENT}"
  database_file="${COMPILE_DB_DIR}/compile_commands.json"
  needs_configure=0

  if [[ ! -f "${database_file}" ]]; then
    needs_configure=1
  elif ! compile_database_covers_sources "${database_file}" >/dev/null 2>&1; then
    needs_configure=1
  elif find "${ROOT_DIR}" \
      \( -path "${ROOT_DIR}/build" -o -path "${ROOT_DIR}/out" -o \
         -path "${ROOT_DIR}/.git" \) -prune -o \
      \( -name CMakeLists.txt -o -name '*.cmake' \) \
      -newer "${database_file}" -print -quit | grep -q .; then
    needs_configure=1
  fi

  if [[ "${needs_configure}" == "1" ]]; then
    configure_tidy_database "${COMPILE_DB_DIR}"
  fi
fi

database_file="${COMPILE_DB_DIR}/compile_commands.json"
if ! compile_database_covers_sources "${database_file}"; then
  printf 'check_style: ERROR: clang-tidy requires a command for every source.\n' >&2
  if [[ -n "${COMPILE_COMMANDS_DIR:-}" ]]; then
    printf 'check_style: unset COMPILE_COMMANDS_DIR to use the managed database.\n' >&2
  fi
  exit 1
fi

if command_is_available sysctl; then
  DEFAULT_JOBS="$(sysctl -n hw.ncpu 2>/dev/null || printf '4')"
else
  DEFAULT_JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf '4')"
fi
TIDY_JOBS="${CLANG_TIDY_JOBS:-${JOBS:-${DEFAULT_JOBS}}}"
if ! [[ "${TIDY_JOBS}" =~ ^[1-9][0-9]*$ ]]; then
  printf 'check_style: ERROR: CLANG_TIDY_JOBS must be a positive integer.\n' >&2
  exit 1
fi

printf 'check_style: run-clang-tidy on %d TU(s) with %s parallel job(s)...\n' \
  "${#FOUND_FILES[@]}" "${TIDY_JOBS}"
if [[ "${FIX_STYLE}" == "1" ]]; then
  tidy_fix_dir="${ROOT_DIR}/build/tidy-fixes-$$"
  rm -rf "${tidy_fix_dir}"
  mkdir -p "${tidy_fix_dir}"
  printf 'check_style: exporting available clang-tidy fixes with %s parallel job(s)...\n' \
    "${TIDY_JOBS}"
  tidy_fix_status=0
  "${RUN_CLANG_TIDY}" \
    -clang-tidy-binary "${CLANG_TIDY}" \
    -p "${COMPILE_DB_DIR}" \
    -j "${TIDY_JOBS}" \
    -config-file "${ROOT_DIR}/.clang-tidy" \
    -warnings-as-errors='' \
    -export-fixes "${tidy_fix_dir}" \
    -quiet \
    "${FOUND_FILES[@]}" || tidy_fix_status=$?

  replacement_status=0
  "${CLANG_APPLY_REPLACEMENTS}" \
    --format \
    --style=file \
    --remove-change-desc-files \
    "${tidy_fix_dir}" || replacement_status=$?
  rm -rf "${tidy_fix_dir}"

  collect_files all
  "${CLANG_FORMAT}" -i "${FOUND_FILES[@]}"
  if [[ "${tidy_fix_status}" != "0" ]]; then
    printf 'check_style: clang-tidy reported diagnostics while applying fixes.\n' \
      >&2
    printf 'check_style: strict verification will list anything still requiring a manual change.\n' \
      >&2
  fi
  if [[ "${replacement_status}" != "0" ]]; then
    printf 'check_style: one or more exported clang-tidy fixes could not be applied cleanly.\n' \
      >&2
    printf 'check_style: strict verification will report any remaining issue.\n' \
      >&2
  fi
  printf 'check_style: automatic fixes applied; running strict verification...\n'
  case "${INSTALL_MISSING_POLICY}" in
    prompt)
      exec "${ROOT_DIR}/check_style.sh" --component "${STYLE_COMPONENT}"
      ;;
    install)
      exec "${ROOT_DIR}/check_style.sh" --component "${STYLE_COMPONENT}" \
        --install-missing
      ;;
    fail)
      exec "${ROOT_DIR}/check_style.sh" --component "${STYLE_COMPONENT}" \
        --no-install-missing
      ;;
  esac
fi

"${RUN_CLANG_TIDY}" \
  -clang-tidy-binary "${CLANG_TIDY}" \
  -p "${COMPILE_DB_DIR}" \
  -j "${TIDY_JOBS}" \
  -config-file "${ROOT_DIR}/.clang-tidy" \
  -warnings-as-errors='*' \
  -quiet \
  "${FOUND_FILES[@]}"
printf 'check_style: convention linting OK.\n'
