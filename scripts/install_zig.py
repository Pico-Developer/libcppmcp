#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Install a verified Zig release for cross-compilation and print its path."""

from __future__ import annotations

import hashlib
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

try:
    from scripts.dependency_manifest import value
except ModuleNotFoundError:
    from dependency_manifest import value


VERSION = value("CPPMCP_ZIG_VERSION")
ASSETS = {
    "aarch64-macos": (
        f"https://ziglang.org/download/{VERSION}/zig-aarch64-macos-{VERSION}.tar.xz",
        value("CPPMCP_ZIG_AARCH64_MACOS_SHA256"),
    ),
    "x86_64-macos": (
        f"https://ziglang.org/download/{VERSION}/zig-x86_64-macos-{VERSION}.tar.xz",
        value("CPPMCP_ZIG_X86_64_MACOS_SHA256"),
    ),
    "aarch64-linux": (
        f"https://ziglang.org/download/{VERSION}/zig-aarch64-linux-{VERSION}.tar.xz",
        value("CPPMCP_ZIG_AARCH64_LINUX_SHA256"),
    ),
    "x86_64-linux": (
        f"https://ziglang.org/download/{VERSION}/zig-x86_64-linux-{VERSION}.tar.xz",
        value("CPPMCP_ZIG_X86_64_LINUX_SHA256"),
    ),
    "x86_64-windows": (
        f"https://ziglang.org/download/{VERSION}/zig-x86_64-windows-{VERSION}.zip",
        value("CPPMCP_ZIG_X86_64_WINDOWS_SHA256"),
    ),
    "aarch64-windows": (
        f"https://ziglang.org/download/{VERSION}/zig-aarch64-windows-{VERSION}.zip",
        value("CPPMCP_ZIG_AARCH64_WINDOWS_SHA256"),
    ),
}


def host_asset_name() -> str:
    system = platform.system().lower()
    machine = platform.machine().lower()
    architecture = {
        "arm64": "aarch64",
        "aarch64": "aarch64",
        "x86_64": "x86_64",
        "amd64": "x86_64",
    }.get(machine)
    operating_system = {
        "darwin": "macos",
        "linux": "linux",
        "windows": "windows",
    }.get(system)
    if architecture is None or operating_system is None:
        raise RuntimeError(f"unsupported Zig installer host: {system}/{machine}")
    return f"{architecture}-{operating_system}"


def zig_executable_name() -> str:
    """Return the Zig executable name for the current host."""
    return "zig.exe" if platform.system().lower() == "windows" else "zig"


def executable_matches_version(executable: Path) -> bool:
    """Return whether an installed Zig executable has the pinned version."""
    try:
        result = subprocess.run(
            [str(executable), "version"],
            check=False,
            capture_output=True,
            text=True,
            timeout=10,
        )
    except (OSError, subprocess.SubprocessError):
        return False
    return result.returncode == 0 and result.stdout.strip() == VERSION


def download_file(url: str, destination: Path) -> None:
    import urllib.request

    with urllib.request.urlopen(url) as response, destination.open("wb") as output:
        shutil.copyfileobj(response, output)


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def extract_archive(archive: Path, destination: Path) -> None:
    """Extract a Zig archive while rejecting paths outside the destination."""
    destination = destination.resolve()
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as package:
            for member in package.infolist():
                extracted = (destination / member.filename).resolve()
                if extracted != destination and destination not in extracted.parents:
                    raise RuntimeError("Zig ZIP archive contains an unsafe path")
            package.extractall(destination)
        return

    with tarfile.open(archive, mode="r:xz") as package:
        members = package.getmembers()
        for member in members:
            extracted = (destination / member.name).resolve()
            if extracted != destination and destination not in extracted.parents:
                raise RuntimeError("Zig tar archive contains an unsafe path")
            if member.issym() or member.islnk():
                link_target = (extracted.parent / member.linkname).resolve()
                if link_target != destination and destination not in link_target.parents:
                    raise RuntimeError("Zig tar archive contains an unsafe link")
        package.extractall(destination, members=members)


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    install_root = root / "build" / "tools" / "zig"
    asset_name = host_asset_name()
    if asset_name not in ASSETS:
        raise RuntimeError(f"Zig {VERSION} has no {asset_name} asset")
    url, expected_sha256 = ASSETS[asset_name]
    destination = install_root / VERSION / asset_name
    executable = destination / zig_executable_name()
    if executable.is_file() and executable_matches_version(executable):
        print(executable)
        return 0
    if destination.exists():
        shutil.rmtree(destination)

    install_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="cppmcp-zig-") as temporary:
        archive_suffix = ".zip" if url.endswith(".zip") else ".tar.xz"
        archive = Path(temporary) / f"zig{archive_suffix}"
        print(f"build: downloading Zig {VERSION} for {asset_name}", file=sys.stderr)
        download_file(url, archive)
        actual = sha256(archive)
        if actual.lower() != expected_sha256.lower():
            raise RuntimeError("downloaded Zig archive failed SHA-256 verification")

        extract_root = Path(temporary) / "extract"
        extract_root.mkdir()
        extract_archive(archive, extract_root)
        directories = [path for path in extract_root.iterdir() if path.is_dir()]
        if len(directories) != 1:
            raise RuntimeError("unexpected Zig archive layout")
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists():
            shutil.rmtree(destination)
        shutil.move(str(directories[0]), destination)

    if not executable.is_file():
        raise RuntimeError("Zig executable missing after installation")
    executable.chmod(executable.stat().st_mode | 0o111)
    if not executable_matches_version(executable):
        shutil.rmtree(destination)
        raise RuntimeError("installed Zig executable has the wrong version")
    print(executable)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"build: Zig installation failed: {error}", file=sys.stderr)
        raise SystemExit(1)
