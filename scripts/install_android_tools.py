#!/usr/bin/env python3
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Install verified Android command-line tools and print sdkmanager's path."""

from __future__ import annotations

import hashlib
import os
import platform
import shutil
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

try:
    from scripts.dependency_manifest import value
except ModuleNotFoundError:
    from dependency_manifest import value


ARCHIVE_ROOT = "https://dl.google.com/android/repository"
COMMAND_LINE_TOOLS_VERSION = value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_VERSION")
ASSETS = {
    "linux": (
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_ARCHIVE"),
        int(value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_SIZE")),
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_LINUX_SHA1"),
    ),
    "macosx": (
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_ARCHIVE"),
        int(value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_SIZE")),
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_MACOS_SHA1"),
    ),
    "windows": (
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_ARCHIVE"),
        int(value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_SIZE")),
        value("CPPMCP_ANDROID_COMMAND_LINE_TOOLS_WINDOWS_SHA1"),
    ),
}


def host_identity() -> tuple[str, str]:
    """Return Android repository host OS and architecture names."""
    system = platform.system().lower()
    machine = platform.machine().lower()
    host_os = {
        "darwin": "macosx",
        "linux": "linux",
        "windows": "windows",
    }.get(system)
    host_arch = {
        "arm64": "aarch64",
        "aarch64": "aarch64",
        "x86_64": "x64",
        "amd64": "x64",
    }.get(machine)
    if host_os is None or host_arch is None:
        raise RuntimeError(f"unsupported Android tools host: {system}/{machine}")
    return host_os, host_arch


def default_sdk_root() -> Path:
    """Return the conventional per-user Android SDK directory."""
    configured = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if configured:
        return Path(configured).expanduser()
    if platform.system().lower() == "darwin":
        return Path.home() / "Library" / "Android" / "sdk"
    if platform.system().lower() == "windows":
        local_app_data = os.environ.get("LOCALAPPDATA")
        if local_app_data:
            return Path(local_app_data) / "Android" / "Sdk"
        return Path.home() / "AppData" / "Local" / "Android" / "Sdk"
    return Path.home() / "Android" / "Sdk"


def selected_asset() -> tuple[str, int, str]:
    """Return the pinned archive name, size, and SHA-1 for this host."""
    host_os, _ = host_identity()
    return ASSETS[host_os]


def file_digest(path: Path, algorithm: str) -> str:
    """Return a file digest using the repository-declared algorithm."""
    digest = hashlib.new(algorithm)
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def extract_zip(archive: Path, destination: Path) -> None:
    """Extract a ZIP archive while rejecting paths outside the destination."""
    destination = destination.resolve()
    with zipfile.ZipFile(archive) as package:
        for member in package.infolist():
            extracted = (destination / member.filename).resolve()
            if extracted != destination and destination not in extracted.parents:
                raise RuntimeError("Android tools archive contains an unsafe path")
        package.extractall(destination)


def sdkmanager_path(sdk_root: Path) -> Path:
    """Return sdkmanager's expected installed path."""
    suffix = ".bat" if platform.system().lower() == "windows" else ""
    return sdk_root / "cmdline-tools" / "latest" / "bin" / f"sdkmanager{suffix}"


def main() -> int:
    sdk_root = default_sdk_root()
    executable = sdkmanager_path(sdk_root)
    if executable.is_file():
        print(executable)
        return 0

    archive_name, expected_size, expected_digest = selected_asset()
    url = f"{ARCHIVE_ROOT}/{archive_name}"

    with tempfile.TemporaryDirectory(prefix="cppmcp-android-tools-") as temporary:
        archive = Path(temporary) / "command-line-tools.zip"
        print(
            f"build: downloading Android command-line tools "
            f"{COMMAND_LINE_TOOLS_VERSION}",
            file=sys.stderr,
        )
        with urllib.request.urlopen(url) as response, archive.open("wb") as output:
            shutil.copyfileobj(response, output)
        if archive.stat().st_size != expected_size:
            raise RuntimeError("Android tools archive size does not match metadata")
        if file_digest(archive, "sha1").lower() != expected_digest.lower():
            raise RuntimeError("Android tools archive failed checksum verification")

        extracted = Path(temporary) / "extracted"
        extracted.mkdir()
        extract_zip(archive, extracted)
        source = extracted / "cmdline-tools"
        if not source.is_dir():
            raise RuntimeError("unexpected Android command-line-tools archive layout")
        destination = sdk_root / "cmdline-tools" / "latest"
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists():
            shutil.rmtree(destination)
        shutil.move(str(source), destination)

    if not executable.is_file():
        raise RuntimeError("sdkmanager is missing after Android tools installation")
    if platform.system().lower() != "windows":
        executable.chmod(executable.stat().st_mode | 0o111)
    print(executable)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print(f"build: Android command-line tools installation failed: {error}", file=sys.stderr)
        raise SystemExit(1)
