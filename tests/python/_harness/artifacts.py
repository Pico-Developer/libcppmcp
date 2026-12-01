# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Resolve packaged artifacts for the current native platform."""

from __future__ import annotations

import platform
from pathlib import Path


def native_platform_name() -> str:
    """Return the build.sh target name for this host."""
    system = platform.system()
    if system == "Darwin":
        return "macos"
    if system == "Linux":
        return "linux"
    if system == "Windows":
        return "windows"
    raise RuntimeError(f"unsupported test host: {system}")


def native_architecture_name() -> str:
    """Return the build.sh architecture name for this host."""
    machine = platform.machine().lower()
    if machine in {"arm64", "aarch64"}:
        return "arm64"
    if machine in {"x86_64", "amd64"}:
        return "x64"
    raise RuntimeError(f"unsupported test architecture: {machine}")


def native_release_prefix() -> Path:
    """Return the default installed Release prefix for this host."""
    root = Path(__file__).resolve().parents[3]
    return root / "out" / native_platform_name() / native_architecture_name() / "release"


def native_binary(name: str) -> Path:
    """Return a named native Release executable."""
    suffix = ".exe" if native_platform_name() == "windows" else ""
    return native_release_prefix() / "bin" / f"{name}{suffix}"
