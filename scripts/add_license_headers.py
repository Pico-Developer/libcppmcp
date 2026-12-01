#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""One-shot helper that stamps the project license header onto first-party
source files. Idempotent: files that already carry the SPDX line are skipped.

Comment leader is chosen per language (``//`` for C++, ``#`` for shell/Python/
CMake). When a file starts with a ``#!`` shebang, the header is inserted after
it so the interpreter directive stays on line 1.
"""

from __future__ import annotations

import pathlib
import sys

COPYRIGHT = "Copyright (c) 2026 ByteDance Ltd. and/or its affiliates"
SPDX = "SPDX-License-Identifier: Apache-2.0"

ROOT = pathlib.Path(__file__).resolve().parent.parent

# Directories that are never first-party source.
EXCLUDED_DIRS = {
    "third_party",
    "build",
    "out",
    "__pycache__",
    ".git",
}
# docs/doxygen is generated; only its parent "docs" tree is otherwise markdown.
EXCLUDED_PATH_PARTS = {("docs", "doxygen")}

CPP_SUFFIXES = {".h", ".hpp", ".cpp", ".cc"}
HASH_SUFFIXES = {".sh", ".py", ".cmake"}
HASH_NAMES = {"CMakeLists.txt"}


def is_excluded(path: pathlib.Path) -> bool:
    parts = path.relative_to(ROOT).parts
    if any(part in EXCLUDED_DIRS for part in parts):
        return True
    for i in range(len(parts) - 1):
        if (parts[i], parts[i + 1]) in EXCLUDED_PATH_PARTS:
            return True
    return False


def comment_leader(path: pathlib.Path) -> str | None:
    if path.suffix in CPP_SUFFIXES:
        return "//"
    if path.suffix in HASH_SUFFIXES or path.name in HASH_NAMES:
        return "#"
    return None


def header_block(leader: str) -> str:
    return f"{leader} {COPYRIGHT}\n{leader} {SPDX}\n"


def stamp(path: pathlib.Path) -> bool:
    leader = comment_leader(path)
    if leader is None:
        return False
    text = path.read_text(encoding="utf-8")
    if SPDX in text[:400]:
        return False  # Already stamped.

    block = header_block(leader)
    lines = text.splitlines(keepends=True)
    if lines and lines[0].startswith("#!"):
        # Preserve the shebang on line 1; header goes right after it.
        new_text = lines[0] + block + "".join(lines[1:])
    else:
        new_text = block + text
    path.write_text(new_text, encoding="utf-8")
    return True


def main() -> int:
    roots = ["libCppMcp", "examples", "tests/cpp", "tests/python", "scripts",
             "cmake"]
    targets: list[pathlib.Path] = []
    for rel in roots:
        base = ROOT / rel
        if not base.exists():
            continue
        for path in sorted(base.rglob("*")):
            if path.is_file() and not is_excluded(path) and comment_leader(path):
                targets.append(path)
    # Root-level build/orchestration files.
    for name in ["CMakeLists.txt", "build.sh", "check_style.sh", "test.sh",
                 "generate_doxygen.sh"]:
        candidate = ROOT / name
        if candidate.exists():
            targets.append(candidate)

    stamped = 0
    for path in targets:
        if stamp(path):
            stamped += 1
    print(f"stamped {stamped} of {len(targets)} candidate files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
