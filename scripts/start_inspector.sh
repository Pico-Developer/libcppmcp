#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
#
# Interactively launches MCP Inspector for an application-selected MCP server.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
AUTO_ACCEPT_INSPECTOR=0
OPEN_BROWSER=1

usage() {
  cat <<'EOF'
Usage:
  ./scripts/start_inspector.sh [options]

Interactively creates a temporary MCP Inspector 2.0.0 configuration and opens
the Web UI for either:
  - a stdio server executable that Inspector will start; or
  - an already-running Streamable HTTP server.

Options:
  --yes, --auto-accept   Approve installing Inspector when it is unavailable.
  --no-open-browser      Print the Web UI URL instead of opening a browser.
  -h, --help             Show this help.

The temporary configuration uses MCP protocolEra "modern", is readable only by
the current user, and is removed when Inspector exits. Each launch selects free
Web UI and sandbox ports, so existing Inspector processes do not need to be
stopped first.
EOF
}

die() {
  printf 'start_inspector: ERROR: %s\n' "$*" >&2
  exit 2
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --yes|--auto-accept)
      AUTO_ACCEPT_INSPECTOR=1
      ;;
    --no-open-browser)
      OPEN_BROWSER=0
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "unknown argument: $1"
      ;;
  esac
  shift
done

prompt_required() {
  local prompt="$1"
  local result_variable="$2"
  local value=""
  while [[ -z "${value}" ]]; do
    printf '%s: ' "${prompt}"
    IFS= read -r value || die "input ended before ${prompt} was provided"
    if [[ -z "${value}" ]]; then
      printf 'A value is required.\n' >&2
    fi
  done
  printf -v "${result_variable}" '%s' "${value}"
}

prompt_default() {
  local prompt="$1"
  local default_value="$2"
  local result_variable="$3"
  local value=""
  printf '%s [%s]: ' "${prompt}" "${default_value}"
  IFS= read -r value || die "input ended while reading ${prompt}"
  printf -v "${result_variable}" '%s' "${value:-${default_value}}"
}

prompt_optional() {
  local prompt="$1"
  local result_variable="$2"
  local value=""
  printf '%s: ' "${prompt}"
  IFS= read -r value || die "input ended while reading ${prompt}"
  printf -v "${result_variable}" '%s' "${value}"
}

prompt_transport() {
  local selection=""
  while true; do
    printf '\nChoose how Inspector should reach your MCP server:\n' >&2
    printf '  1) stdio (Inspector starts the server executable)\n' >&2
    printf '  2) HTTP  (connect to an already-running Streamable HTTP server)\n' >&2
    printf 'Select [1-2]: ' >&2
    IFS= read -r selection || die "input ended before a transport was selected"
    case "${selection}" in
      1)
        printf 'stdio\n'
        return
        ;;
      2)
        printf 'http\n'
        return
        ;;
      *)
        printf 'Invalid selection: %s\n' "${selection}" >&2
        ;;
    esac
  done
}

resolve_executable() {
  local value="$1"
  local expanded="${value}"
  if [[ "${expanded}" == "~/"* ]]; then
    expanded="${HOME}/${expanded#~/}"
  fi
  if [[ "${expanded}" != */* ]]; then
    expanded="$(command -v "${expanded}" || true)"
  elif [[ "${expanded}" != /* ]]; then
    expanded="$(cd "$(dirname "${expanded}")" 2>/dev/null && pwd)/$(
      basename "${expanded}"
    )"
  fi
  [[ -n "${expanded}" && -f "${expanded}" && -x "${expanded}" ]] ||
    die "server executable was not found or is not executable: ${value}"
  printf '%s\n' "${expanded}"
}

resolve_directory() {
  local value="$1"
  if [[ -z "${value}" ]]; then
    printf '\n'
    return
  fi
  if [[ "${value}" == "~/"* ]]; then
    value="${HOME}/${value#~/}"
  fi
  [[ -d "${value}" ]] || die "working directory does not exist: ${value}"
  (cd "${value}" && pwd)
}

append_prompted_values() {
  local prompt="$1"
  local destination="$2"
  local value=""
  while true; do
    printf '%s: ' "${prompt}"
    IFS= read -r value || die "input ended while reading ${prompt}"
    [[ -n "${value}" ]] || return 0
    printf '%s\n' "${value}" >>"${destination}"
  done
}

select_inspector_ports() {
  python3 - <<'PY'
import errno
import socket


def reserve_loopback_port():
    for _ in range(100):
        sockets = []
        ipv4 = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        ipv4.bind(("127.0.0.1", 0))
        port = int(ipv4.getsockname()[1])
        sockets.append(ipv4)

        ipv6 = None
        try:
            ipv6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            try:
                ipv6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            except OSError:
                pass
            ipv6.bind(("::1", port))
            sockets.append(ipv6)
        except OSError as error:
            if error.errno not in {
                errno.EAFNOSUPPORT,
                errno.EADDRNOTAVAIL,
                errno.EPROTONOSUPPORT,
            }:
                if ipv6 is not None:
                    ipv6.close()
                for reserved in sockets:
                    reserved.close()
                continue
        return port, sockets
    raise RuntimeError("could not reserve a free loopback port")


client_port, client_sockets = reserve_loopback_port()
sandbox_port, sandbox_sockets = reserve_loopback_port()
print(client_port, sandbox_port)
for reserved in client_sockets + sandbox_sockets:
    reserved.close()
PY
}

umask 077
TEMPORARY_DIR="$(mktemp -d "${TMPDIR:-/tmp}/cppmcp-inspector.XXXXXX")"
cleanup() {
  rm -rf "${TEMPORARY_DIR}"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM

CONFIG_PATH="${TEMPORARY_DIR}/mcp.json"

TRANSPORT="$(prompt_transport)"
prompt_default "Inspector server name" "my-server" SERVER_NAME

if [[ "${TRANSPORT}" == "stdio" ]]; then
  printf '\nInspector will start a new server process for stdio.\n'
  prompt_required "Server executable path" SERVER_COMMAND
  SERVER_COMMAND="$(resolve_executable "${SERVER_COMMAND}")"

  ARGUMENTS_PATH="${TEMPORARY_DIR}/arguments.txt"
  ENVIRONMENT_PATH="${TEMPORARY_DIR}/environment.txt"
  : >"${ARGUMENTS_PATH}"
  : >"${ENVIRONMENT_PATH}"
  printf 'Enter one command argument at a time. Submit an empty line when done.\n'
  append_prompted_values "Argument" "${ARGUMENTS_PATH}"
  prompt_optional "Working directory (optional)" WORKING_DIRECTORY
  WORKING_DIRECTORY="$(resolve_directory "${WORKING_DIRECTORY}")"
  printf 'Enter optional environment entries as NAME=VALUE. Submit an empty line when done.\n'
  append_prompted_values "Environment" "${ENVIRONMENT_PATH}"

  python3 - \
    "${ROOT_DIR}" "${CONFIG_PATH}" "${SERVER_NAME}" "${SERVER_COMMAND}" \
    "${WORKING_DIRECTORY}" "${ARGUMENTS_PATH}" "${ENVIRONMENT_PATH}" <<'PY'
from pathlib import Path
import re
import sys

root, config_path, server_name, command, cwd, arguments_path, environment_path = (
    sys.argv[1:]
)
sys.path.insert(0, root)
from scripts import inspector_tools

arguments = Path(arguments_path).read_text(encoding="utf-8").splitlines()
environment = {}
for entry in Path(environment_path).read_text(encoding="utf-8").splitlines():
    name, separator, value = entry.partition("=")
    if not separator or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
        raise SystemExit(f"Invalid environment entry: {entry!r}")
    environment[name] = value

inspector_tools.write_stdio_config(
    Path(config_path),
    command,
    arguments,
    server_name=server_name,
    working_directory=cwd,
    environment=environment,
)
PY
else
  printf '\nStart your Streamable HTTP server before continuing.\n'
  prompt_default "MCP endpoint URL" "http://127.0.0.1:3000/mcp" SERVER_URL
  HEADERS_PATH="${TEMPORARY_DIR}/headers.txt"
  : >"${HEADERS_PATH}"
  printf 'Enter optional HTTP headers as Name: Value. Submit an empty line when done.\n'
  printf 'For bearer authentication, use: Authorization: Bearer <token>\n'
  append_prompted_values "Header" "${HEADERS_PATH}"

  python3 - \
    "${ROOT_DIR}" "${CONFIG_PATH}" "${SERVER_NAME}" "${SERVER_URL}" \
    "${HEADERS_PATH}" <<'PY'
from pathlib import Path
import sys

root, config_path, server_name, server_url, headers_path = sys.argv[1:]
sys.path.insert(0, root)
from scripts import inspector_tools
from urllib.parse import urlparse

parsed_url = urlparse(server_url)
if parsed_url.scheme not in {"http", "https"} or not parsed_url.netloc:
    raise SystemExit(f"Invalid Streamable HTTP URL: {server_url!r}")

headers = {}
for entry in Path(headers_path).read_text(encoding="utf-8").splitlines():
    name, separator, value = entry.partition(":")
    name = name.strip()
    if not separator or not name:
        raise SystemExit(f"Invalid HTTP header entry: {entry!r}")
    headers[name] = value.lstrip(" \t")

inspector_tools.write_http_config(
    Path(config_path),
    server_url,
    server_name=server_name,
    headers=headers,
)
PY
fi

ENSURE_ARGUMENTS=(ensure)
if [[ "${AUTO_ACCEPT_INSPECTOR}" == "1" ]]; then
  ENSURE_ARGUMENTS+=(--yes)
fi
INSPECTOR_BIN="$(
  python3 "${ROOT_DIR}/scripts/inspector_tools.py" "${ENSURE_ARGUMENTS[@]}"
)"

read -r CLIENT_PORT SANDBOX_PORT < <(select_inspector_ports)
[[ -n "${CLIENT_PORT}" && -n "${SANDBOX_PORT}" &&
   "${CLIENT_PORT}" != "${SANDBOX_PORT}" ]] ||
  die "could not select distinct Inspector ports"

printf '\nStarting MCP Inspector for %s.\n' "${SERVER_NAME}"
printf 'Inspector Web UI port: %s; sandbox port: %s.\n' \
  "${CLIENT_PORT}" "${SANDBOX_PORT}"
printf 'The temporary connection configuration will be deleted on exit.\n'
printf 'Press Ctrl-C to stop Inspector.\n\n'

if [[ "${OPEN_BROWSER}" == "1" ]]; then
  HOST=127.0.0.1 \
    CLIENT_PORT="${CLIENT_PORT}" \
    MCP_SANDBOX_PORT="${SANDBOX_PORT}" \
    MCP_AUTO_OPEN_ENABLED=true \
    "${INSPECTOR_BIN}" --web --config "${CONFIG_PATH}"
else
  HOST=127.0.0.1 \
    CLIENT_PORT="${CLIENT_PORT}" \
    MCP_SANDBOX_PORT="${SANDBOX_PORT}" \
    MCP_AUTO_OPEN_ENABLED=false \
    "${INSPECTOR_BIN}" --web --config "${CONFIG_PATH}"
fi
