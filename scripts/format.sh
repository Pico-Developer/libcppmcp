#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Applies automatic C++ formatting and convention fixes, then verifies the
# repository with the same strict gate used by build.sh.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
  cat <<'EOF'
Usage:
  ./scripts/format.sh [--install-missing|--no-install-missing]

Applies clang-format and available clang-tidy fix-its to all first-party C++,
then runs the strict style gate. Review the resulting diff before committing.
EOF
}

INSTALL_POLICY_ARGUMENT=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --install-missing|--no-install-missing)
      INSTALL_POLICY_ARGUMENT="$1"
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      printf 'format: ERROR: unknown argument %s.\n' "$1" >&2
      usage >&2
      exit 2
      ;;
  esac
  shift
done

if [[ -n "${INSTALL_POLICY_ARGUMENT}" ]]; then
  "${ROOT_DIR}/check_style.sh" --fix "${INSTALL_POLICY_ARGUMENT}"
else
  "${ROOT_DIR}/check_style.sh" --fix
fi

printf 'format: automatic fixes and strict verification completed.\n'
printf 'format: review the resulting diff before committing.\n'
