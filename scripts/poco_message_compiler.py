#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0

"""Generate the static-build header expected from POCO's pocomsg.mc file.

POCO's build normally runs a platform message compiler over pocomsg.mc to
produce this header. Static/cross builds have no such compiler available, so
this script emits the equivalent header directly, letting POCO Foundation
compile without the native tool. Invoked from the dependency build.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys


MESSAGE_ID_PATTERN = re.compile(r"^MessageId=(0[xX][0-9a-fA-F]+|[0-9]+)$")
SYMBOL_PATTERN = re.compile(r"^SymbolicName=([A-Za-z_][A-Za-z0-9_]*)$")


def parse_arguments(argv: list[str]) -> argparse.Namespace:
    """Parse the subset of Microsoft Message Compiler flags used by POCO."""

    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("-h", dest="header_directory", required=True)
    parser.add_argument("-r", dest="resource_directory", required=True)
    parser.add_argument("source")
    return parser.parse_args(argv)


def read_definitions(source: Path) -> list[tuple[str, int]]:
    """Extract each explicit MessageId/SymbolicName pair from `source`."""

    definitions: list[tuple[str, int]] = []
    current_id: int | None = None
    for raw_line in source.read_text(encoding="utf-8-sig").splitlines():
        line = raw_line.strip()
        id_match = MESSAGE_ID_PATTERN.match(line)
        if id_match:
            current_id = int(id_match.group(1), 0)
            continue
        symbol_match = SYMBOL_PATTERN.match(line)
        if symbol_match:
            if current_id is None:
                raise ValueError(
                    f"{source}: SymbolicName appears before MessageId"
                )
            definitions.append((symbol_match.group(1), current_id))
            current_id = None

    if not definitions:
        raise ValueError(f"{source}: no message definitions found")
    symbols = [symbol for symbol, _value in definitions]
    if len(symbols) != len(set(symbols)):
        raise ValueError(f"{source}: duplicate SymbolicName")
    return definitions


def write_header(
    output: Path,
    definitions: list[tuple[str, int]],
) -> None:
    """Write the generated C header consumed by POCO Foundation."""

    lines = [
        "/* Generated from pocomsg.mc for a static POCO build. */",
        "#ifndef POCO_POCOMSG_INCLUDED",
        "#define POCO_POCOMSG_INCLUDED",
        "",
    ]
    lines.extend(
        f"#define {symbol} 0x{value:08X}L"
        for symbol, value in definitions
    )
    lines.extend(("", "#endif", ""))
    output.write_text("\n".join(lines), encoding="utf-8")


def main(argv: list[str]) -> int:
    """Generate the header and placeholder resource requested by CMake."""

    arguments = parse_arguments(argv)
    source = Path(arguments.source).resolve()
    header_directory = Path(arguments.header_directory)
    resource_directory = Path(arguments.resource_directory)
    header_directory.mkdir(parents=True, exist_ok=True)
    resource_directory.mkdir(parents=True, exist_ok=True)

    try:
        definitions = read_definitions(source)
    except (OSError, ValueError) as error:
        print(f"poco_message_compiler: {error}", file=sys.stderr)
        return 1

    output_stem = source.stem
    write_header(header_directory / f"{output_stem}.h", definitions)
    (resource_directory / f"{output_stem}.rc").write_text(
        "/* Static POCO builds do not embed a message-table resource. */\n",
        encoding="utf-8",
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
