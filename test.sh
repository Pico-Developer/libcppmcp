#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Test entry point. Two top-level modes:
#   automated  - run the full non-Inspector pytest suite against packaged out/
#                artifacts (this is what CI runs).
#   inspector  - drive the official MCP Inspector (CLI/Web smoke tests or a
#                guided interactive Web UI session) against the reference server.
#
# Run with no arguments for an interactive menu, or see usage() below for the
# non-interactive flags. Inspector mode needs Node.js 22.19+ and Inspector
# 2.0.0 and never downloads without --yes/--auto-accept.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${OUT_DIR:-${ROOT_DIR}/out}"

source "${ROOT_DIR}/scripts/build_tools.sh"

MODE=""
INSPECTOR_TRANSPORT=""
INSPECTOR_RUN=""
OPEN_BROWSER="1"
AUTO_ACCEPT_INSPECTOR="0"

usage() {
  cat <<'EOF'
Usage:
  ./test.sh [options]

Interactive mode (default):
  ./test.sh
    1) Automated test
    2) Inspector

Non-interactive examples:
  ./test.sh --mode automated
  ./test.sh --mode inspector --inspector-transport stdio --inspector-run automated
  ./test.sh --mode inspector --inspector-transport http --inspector-run interactive
  ./test.sh --inspector --transport all --interactive

Options:
  --mode automated|inspector        Select top-level test mode.
  --automated                       Shortcut for --mode automated.
  --inspector                       Shortcut for --mode inspector.

  --inspector-transport stdio|http|all
  --transport stdio|http|all        Inspector transport selection.

  --inspector-run automated|interactive
  --inspector-automated             Run automated Inspector tests.
  --interactive                     Run guided Inspector Web UI test.

  --open-browser                    Open browser for interactive Inspector mode (default).
  --no-open-browser                 Print the Web UI URL but do not open a browser.
  --yes, --auto-accept              Approve downloading MCP Inspector when unavailable.

  -h, --help                        Show this help.

Notes:
  - Automated mode runs the complete non-Inspector pytest suite against packaged
    out/ artifacts.
  - Inspector mode requires Node.js 22.19+ and Inspector 2.0.0.
  - Inspector automated mode runs CLI and Web smoke tests in Modern protocol mode.
  - Inspector interactive mode launches the guided Web UI in Modern protocol mode.
  - Inspector 2.0.0 is never downloaded without consent. Pass --yes or
    --auto-accept to approve installation in unattended environments.
EOF
}

die() {
  printf 'ERROR: %s\n' "$*" >&2
  exit 2
}

validate_choice() {
  local value="$1"
  local name="$2"
  shift 2
  local allowed=("$@")
  local item
  for item in "${allowed[@]}"; do
    if [[ "${value}" == "${item}" ]]; then
      return 0
    fi
  done
  die "invalid ${name}: ${value} (expected one of: ${allowed[*]})"
}

prompt_choice() {
  local prompt="$1"
  local __resultvar="$2"
  shift 2
  local options=("$@")
  local answer=""
  local max=${#options[@]}

  if [[ ! -t 0 ]]; then
    die "${prompt} requires input, but stdin is not interactive. Pass command line arguments instead."
  fi

  while true; do
    printf '\n%s\n' "${prompt}"
    local i=1
    local option
    for option in "${options[@]}"; do
      printf '  %d) %s\n' "${i}" "${option}"
      i=$((i + 1))
    done
    printf 'Select [1-%d]: ' "${max}"
    read -r answer

    if [[ "${answer}" =~ ^[0-9]+$ ]] && (( answer >= 1 && answer <= max )); then
      printf -v "${__resultvar}" '%s' "${options[$((answer - 1))]}"
      return 0
    fi
    printf 'Invalid selection: %s\n' "${answer}" >&2
  done
}

parse_args() {
  while [[ $# -gt 0 ]]; do
    case "$1" in
      -h|--help)
        usage
        exit 0
        ;;
      --mode)
        [[ $# -ge 2 ]] || die "--mode requires a value"
        MODE="$2"
        shift 2
        ;;
      --mode=*)
        MODE="${1#*=}"
        shift
        ;;
      --automated)
        MODE="automated"
        shift
        ;;
      --inspector)
        MODE="inspector"
        shift
        ;;
      --inspector-transport|--transport)
        [[ $# -ge 2 ]] || die "$1 requires a value"
        INSPECTOR_TRANSPORT="$2"
        shift 2
        ;;
      --inspector-transport=*|--transport=*)
        INSPECTOR_TRANSPORT="${1#*=}"
        shift
        ;;
      --inspector-run)
        [[ $# -ge 2 ]] || die "--inspector-run requires a value"
        INSPECTOR_RUN="$2"
        shift 2
        ;;
      --inspector-run=*)
        INSPECTOR_RUN="${1#*=}"
        shift
        ;;
      --inspector-automated)
        INSPECTOR_RUN="automated"
        shift
        ;;
      --interactive)
        INSPECTOR_RUN="interactive"
        shift
        ;;
      --open-browser)
        OPEN_BROWSER="1"
        shift
        ;;
      --no-open-browser)
        OPEN_BROWSER="0"
        shift
        ;;
      --yes|--auto-accept)
        AUTO_ACCEPT_INSPECTOR="1"
        shift
        ;;
      *)
        die "unknown argument: $1"
        ;;
    esac
  done
}

native_prefix() {
  printf '%s/%s/%s/release\n' \
    "${OUT_DIR}" "$(host_platform)" "$(host_architecture)"
}

require_executable() {
  local path="$1"
  if [[ ! -x "${path}" ]]; then
    printf 'Missing executable %s. Run ./build.sh first.\n' "${path}" >&2
    exit 1
  fi
}

require_file() {
  local path="$1"
  if [[ ! -f "${path}" ]]; then
    printf 'Missing file %s. Run ./build.sh first.\n' "${path}" >&2
    exit 1
  fi
}

configure_automated_artifacts() {
  local prefix
  prefix="$(native_prefix)"
  local executable_suffix=""
  if [[ "$(host_platform)" == "windows" ]]; then
    executable_suffix=".exe"
  fi
  local required_bins=(
    "${prefix}/bin/mcp_test_server${executable_suffix}"
    "${prefix}/bin/mcp_test_client${executable_suffix}"
    "${prefix}/bin/mcp_schema_validator${executable_suffix}"
    "${prefix}/bin/math3d_server${executable_suffix}"
    "${prefix}/bin/math3d_client${executable_suffix}"
  )
  local required_files=(
    "${prefix}/bin/mcpfolder/praveen.jpeg"
  )
  if [[ "$(host_platform)" == "windows" ]]; then
    unset MCP_BASH_SERVER_BIN
  else
    required_bins+=("${prefix}/bin/mcp_bash_server")
    export MCP_BASH_SERVER_BIN="${prefix}/bin/mcp_bash_server"
  fi

  local bin
  for bin in "${required_bins[@]}"; do
    require_executable "${bin}"
  done
  local file
  for file in "${required_files[@]}"; do
    require_file "${file}"
  done

  export MCP_TEST_SERVER_BIN="${prefix}/bin/mcp_test_server${executable_suffix}"
  export MCP_TEST_CLIENT_BIN="${prefix}/bin/mcp_test_client${executable_suffix}"
  export MCP_SCHEMA_VALIDATOR_BIN="${prefix}/bin/mcp_schema_validator${executable_suffix}"
  export MCP_MATH3D_SERVER_BIN="${prefix}/bin/math3d_server${executable_suffix}"
  export MCP_MATH3D_CLIENT_BIN="${prefix}/bin/math3d_client${executable_suffix}"
  export MCP_MATH3D_PORTRAIT="${prefix}/bin/mcpfolder/praveen.jpeg"
}

configure_inspector_artifacts() {
  if [[ "$(host_platform)" == "windows" ]]; then
    die "the bash-shell Inspector example is unavailable on Windows"
  fi
  export MCP_BASH_SERVER_BIN="$(native_prefix)/bin/mcp_bash_server"
  require_executable "${MCP_BASH_SERVER_BIN}"
}

resolve_interactive_choices() {
  if [[ -z "${MODE}" ]]; then
    prompt_choice "Choose test option:" MODE "Automated test" "Inspector"
    case "${MODE}" in
      "Automated test") MODE="automated" ;;
      "Inspector") MODE="inspector" ;;
    esac
  fi

  validate_choice "${MODE}" "mode" automated inspector

  if [[ "${MODE}" == "inspector" ]]; then
    if [[ -z "${INSPECTOR_TRANSPORT}" ]]; then
      prompt_choice "Choose Inspector transport:" INSPECTOR_TRANSPORT "stdio" "http" "all"
    fi
    validate_choice "${INSPECTOR_TRANSPORT}" "inspector transport" stdio http all

    if [[ -z "${INSPECTOR_RUN}" ]]; then
      prompt_choice "Choose Inspector test style:" INSPECTOR_RUN "interactive" "automated"
    fi
    validate_choice "${INSPECTOR_RUN}" "inspector run" automated interactive
  fi
}

run_automated_tests() {
  python3 -m pytest tests/python
}

ensure_inspector() {
  local args=(scripts/inspector_tools.py ensure)
  if [[ "${AUTO_ACCEPT_INSPECTOR}" == "1" ]]; then
    args+=(--yes)
  elif [[ ! -t 0 ]]; then
    args+=(--no-prompt)
  fi

  local executable
  if ! executable="$(python3 "${args[@]}")"; then
    die "MCP Inspector is required for Inspector mode"
  fi
  export MCP_INSPECTOR_BIN="${executable}"
  printf 'Inspector: using %s\n' "${MCP_INSPECTOR_BIN}"
}

run_inspector_automated_tests() {
  local transport="$1"
  case "${transport}" in
    stdio)
      python3 -m pytest -m inspector \
        tests/python/test_bash_shell_mcp_server_inspector.py::test_inspector_stdio_smoke
      ;;
    http)
      python3 -m pytest -m inspector \
        tests/python/test_bash_shell_mcp_server_inspector.py::test_inspector_http_smoke
      ;;
    all)
      python3 -m pytest -m inspector \
        tests/python/test_bash_shell_mcp_server_inspector.py
      ;;
    *)
      die "invalid inspector transport: ${transport}"
      ;;
  esac
}

run_inspector_interactive_test() {
  local transport="$1"
  local args=(
    scripts/inspector_webui_runner.py
    --bin "${MCP_BASH_SERVER_BIN}"
    --transport "${transport}"
    --inspector-bin "${MCP_INSPECTOR_BIN}"
  )
  if [[ "${OPEN_BROWSER}" != "1" ]]; then
    args+=(--no-open-browser)
  fi
  python3 "${args[@]}"
}

main() {
  parse_args "$@"
  cd "${ROOT_DIR}"
  resolve_interactive_choices

  case "${MODE}" in
    automated)
      configure_automated_artifacts
      run_automated_tests
      ;;
    inspector)
      configure_inspector_artifacts
      ensure_inspector
      case "${INSPECTOR_RUN}" in
        automated)
          run_inspector_automated_tests "${INSPECTOR_TRANSPORT}"
          ;;
        interactive)
          run_inspector_interactive_test "${INSPECTOR_TRANSPORT}"
          ;;
      esac
      ;;
  esac
}

main "$@"
