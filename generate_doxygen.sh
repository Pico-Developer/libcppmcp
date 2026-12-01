#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Regenerates the API documentation under docs/doxygen.
#
# Produces two trees: user/ (public headers only, from Doxyfile) and
# contributor/ (full source, from Doxyfile.contributor). Warnings are fatal
# for the public build, so an undocumented public symbol fails this script.
# Run after changing public headers; --install-missing installs doxygen when
# absent.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
USER_OUTPUT_DIR="${ROOT_DIR}/docs/doxygen/user"
CONTRIBUTOR_OUTPUT_DIR="${ROOT_DIR}/docs/doxygen/contributor"
INSTALL_MISSING_POLICY="prompt"

# Read the project version from the single source of truth so the generated
# docs never drift from the library version. Extracts the quoted value from
# `set(CPPMCP_VERSION "x.y.z")` in cmake/CppMcpVersion.cmake.
read_project_version() {
  local version_file="${ROOT_DIR}/cmake/CppMcpVersion.cmake"
  local version
  version="$(sed -n 's/.*CPPMCP_VERSION[^"]*"\([^"]*\)".*/\1/p' \
    "${version_file}")"
  if [[ -z "${version}" ]]; then
    printf 'generate_doxygen: could not read CPPMCP_VERSION from %s\n' \
      "${version_file}" >&2
    return 1
  fi
  printf '%s' "${version}"
}

usage() {
  cat <<'EOF'
Usage:
  ./generate_doxygen.sh [--install-missing|--no-install-missing]

Options:
  --install-missing      Install Doxygen without prompting when missing.
  --no-install-missing   Fail instead of prompting when Doxygen is missing.
  -h, --help             Show this help.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --install-missing)
      INSTALL_MISSING_POLICY="install"
      ;;
    --no-install-missing)
      INSTALL_MISSING_POLICY="fail"
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      printf 'generate_doxygen: unknown option %s\n' "$1" >&2
      usage >&2
      exit 2
      ;;
  esac
  shift
done

command_is_available() {
  command -v "$1" >/dev/null 2>&1
}

run_as_root() {
  if [[ "$(id -u)" -eq 0 ]]; then
    "$@"
  elif command_is_available sudo; then
    sudo "$@"
  else
    printf 'generate_doxygen: root privileges are required to install Doxygen.\n' >&2
    return 1
  fi
}

install_doxygen() {
  if [[ "$(uname -s)" == "Darwin" ]] && command_is_available brew; then
    brew install doxygen
    return $?
  fi
  if command_is_available apt-get; then
    run_as_root apt-get update &&
      run_as_root apt-get install -y doxygen
    return $?
  fi
  if command_is_available dnf; then
    run_as_root dnf install -y doxygen
    return $?
  fi
  printf 'generate_doxygen: no supported package manager was found.\n' >&2
  return 1
}

ensure_doxygen() {
  if command_is_available doxygen; then
    return 0
  fi

  printf 'generate_doxygen: Doxygen is not installed.\n' >&2
  case "${INSTALL_MISSING_POLICY}" in
    install) ;;
    fail)
      printf 'generate_doxygen: install Doxygen and run the command again.\n' >&2
      return 1
      ;;
    prompt)
      if [[ ! -t 0 ]]; then
        printf 'generate_doxygen: rerun with --install-missing to install Doxygen.\n' >&2
        return 1
      fi
      printf 'generate_doxygen: install Doxygen and try again? [y/N] ' >&2
      local reply
      if ! read -r reply || [[ ! "${reply}" =~ ^[Yy] ]]; then
        printf 'generate_doxygen: install Doxygen and run the command again.\n' >&2
        return 1
      fi
      ;;
    *)
      printf 'generate_doxygen: invalid missing-tool policy: %s\n' \
        "${INSTALL_MISSING_POLICY}" >&2
      return 1
      ;;
  esac

  install_doxygen
  if ! command_is_available doxygen; then
    printf 'generate_doxygen: Doxygen is unavailable after installation.\n' >&2
    return 1
  fi
}

normalize_generated_text() {
  if ! command_is_available python3; then
    printf 'generate_doxygen: Python 3 is required to normalize generated HTML.\n' >&2
    return 1
  fi

  python3 - "$@" <<'PY'
from pathlib import Path
import sys

text_extensions = {".css", ".html", ".js", ".svg"}
for root_value in sys.argv[1:]:
    root = Path(root_value)
    for path in root.rglob("*"):
        if not path.is_file() or path.suffix not in text_extensions:
            continue
        text = path.read_text(encoding="utf-8")
        lines = [line.rstrip(" \t") for line in text.splitlines()]
        while lines and not lines[-1]:
            lines.pop()
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
PY
}

ensure_doxygen

CPPMCP_VERSION="$(read_project_version)"
printf 'generate_doxygen: documenting libCppMcp %s\n' "${CPPMCP_VERSION}"

printf 'generate_doxygen: removing old user output at %s\n' \
  "${USER_OUTPUT_DIR}"
printf 'generate_doxygen: removing old contributor output at %s\n' \
  "${CONTRIBUTOR_OUTPUT_DIR}"
rm -rf "${USER_OUTPUT_DIR}" "${CONTRIBUTOR_OUTPUT_DIR}"
mkdir -p "${USER_OUTPUT_DIR}" "${CONTRIBUTOR_OUTPUT_DIR}"

# PROJECT_NUMBER is injected here from CPPMCP_VERSION rather than hardcoded in
# the Doxyfile: appending a config line to doxygen's stdin overrides the file's
# value, keeping cmake/CppMcpVersion.cmake the single source of truth.
printf 'generate_doxygen: generating public user API documentation...\n'
(
  cd "${ROOT_DIR}"
  cat Doxyfile - <<EOF | doxygen -
PROJECT_NUMBER = "${CPPMCP_VERSION}"
EOF
)

printf 'generate_doxygen: generating complete contributor documentation...\n'
(
  cd "${ROOT_DIR}"
  cat Doxyfile.contributor - <<EOF | doxygen -
PROJECT_NUMBER = "${CPPMCP_VERSION}"
EOF
)

printf 'generate_doxygen: normalizing generated text for clean diffs...\n'
normalize_generated_text "${USER_OUTPUT_DIR}" "${CONTRIBUTOR_OUTPUT_DIR}"

if [[ ! -f "${USER_OUTPUT_DIR}/index.html" ]]; then
  printf 'generate_doxygen: expected %s was not generated.\n' \
    "${USER_OUTPUT_DIR}/index.html" >&2
  exit 1
fi
if [[ ! -f "${CONTRIBUTOR_OUTPUT_DIR}/index.html" ]]; then
  printf 'generate_doxygen: expected %s was not generated.\n' \
    "${CONTRIBUTOR_OUTPUT_DIR}/index.html" >&2
  exit 1
fi
for namespace in CppMcp CppMcpClient CppMcpServer; do
  namespace_page="${USER_OUTPUT_DIR}/namespace${namespace}.html"
  if [[ ! -f "${namespace_page}" ]]; then
    printf 'generate_doxygen: public namespace %s is missing from %s.\n' \
      "${namespace}" "${USER_OUTPUT_DIR}" >&2
    exit 1
  fi
done

if find "${USER_OUTPUT_DIR}" -maxdepth 1 -type f \
    \( -name '*_8cpp.html' -o -name '*_8cc.html' \) -print -quit |
    grep -q .; then
  printf 'generate_doxygen: public reference unexpectedly contains implementation files.\n' >&2
  exit 1
fi

if find "${CONTRIBUTOR_OUTPUT_DIR}" -maxdepth 1 -type f \
    -name '*_source.html' -print -quit | grep -q .; then
  printf 'generate_doxygen: contributor reference unexpectedly contains source-browser pages.\n' >&2
  exit 1
fi

# Prevent static-site hosts such as GitHub Pages from filtering generated files
# whose names begin with an underscore.
: >"${USER_OUTPUT_DIR}/.nojekyll"
: >"${CONTRIBUTOR_OUTPUT_DIR}/.nojekyll"

printf 'generate_doxygen: user documentation is ready at %s\n' \
  "${USER_OUTPUT_DIR}/index.html"
printf 'generate_doxygen: contributor documentation is ready at %s\n' \
  "${CONTRIBUTOR_OUTPUT_DIR}/index.html"
