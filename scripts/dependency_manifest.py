# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Read pinned build dependency values from the canonical CMake manifest."""

from __future__ import annotations

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "cmake" / "CppMcpDependencies.cmake"


def value(name: str) -> str:
    contents = MANIFEST.read_text(encoding="utf-8")
    match = re.search(
        rf"set\(\s*{re.escape(name)}\s+\"([^\"]+)\"\s*\)",
        contents,
        re.MULTILINE,
    )
    if match is None:
        raise RuntimeError(f"missing dependency manifest value: {name}")
    return match.group(1)
