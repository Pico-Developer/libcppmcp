# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Focused tests for the multi-platform build entry point."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from _harness.artifacts import (
    native_architecture_name,
    native_platform_name,
    native_release_prefix,
)


ROOT = Path(__file__).resolve().parents[2]
BUILD_SCRIPT = ROOT / "build.sh"
DEPENDENCY_SCRIPT = ROOT / "scripts" / "build_dependencies.sh"
DEPENDENCY_MANIFEST = ROOT / "cmake" / "CppMcpDependencies.cmake"
LIBRARY_CMAKE = ROOT / "libCppMcp" / "CMakeLists.txt"
ROOT_CMAKE = ROOT / "CMakeLists.txt"
FORMAT_SCRIPT = ROOT / "scripts" / "format.sh"
PLATFORM_BUILD_SCRIPT = ROOT / "scripts" / "build_platform.sh"
sys.path.insert(0, str(ROOT))

from scripts import (  # noqa: E402
    install_android_tools,
    install_zig,
    poco_message_compiler,
)


def run_build_dry_run(*arguments: str, env: dict[str, str] | None = None) -> str:
    """Run build.sh without tool checks or builds and return stdout."""
    environment = os.environ.copy()
    if env:
        environment.update(env)
    result = subprocess.run(
        [str(BUILD_SCRIPT), "--dry-run", "--skip-style", *arguments],
        cwd=ROOT,
        env=environment,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stderr
    return result.stdout


def configure_profile(tmp_path: Path, profile: str) -> Path:
    """Configure one canonical CMake profile and return its build directory."""

    build_dir = tmp_path / profile
    cmake = shutil.which("cmake")
    ninja = shutil.which("ninja")
    if ninja is None and os.name != "nt":
        resolved = subprocess.run(
            [
                "bash",
                "-c",
                (
                    "source scripts/build_tools.sh; "
                    "INSTALL_MISSING_POLICY=fail; "
                    "ensure_common_build_tools >/dev/null; "
                    'printf "%s" "${RESOLVED_NINJA}"'
                ),
            ],
            cwd=ROOT,
            check=False,
            capture_output=True,
            text=True,
        )
        if resolved.returncode == 0:
            ninja = resolved.stdout
    if cmake is None or not ninja:
        pytest.skip("CMake and Ninja are required for profile tests")
    result = subprocess.run(
        [
            cmake,
            "-S",
            str(ROOT),
            "-B",
            str(build_dir),
            "-G",
            "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={ninja}",
            f"-DCPPMCP_BUILD_PROFILE={profile}",
        ],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    return build_dir


def test_default_matrix_lists_every_platform_and_configuration() -> None:
    output = run_build_dry_run()
    assert "Build component: all" in output
    assert (
        "Component scope: library, tests, examples, packages, and Doxygen"
        in output
    )
    assert "docs/doxygen/{user,contributor}" in output
    for target in (
        "out/macos/",
        "out/linux/",
        "out/windows/x64/release",
        "out/windows/x64/debug",
        "out/aosp/arm64-v8a/release",
        "out/aosp/arm64-v8a/debug",
    ):
        assert target in output


def test_selected_platforms_and_configuration_are_honored() -> None:
    output = run_build_dry_run(
        "--release-only",
        "linux",
        "aosp",
        env={"CPPMCP_LINUX_ARCH": "arm64", "ANDROID_ABI": "x86_64"},
    )
    assert "out/linux/arm64/release" in output
    assert "out/aosp/x86_64/release" in output
    assert "/debug" not in output
    assert "out/macos/" not in output
    assert "out/windows/" not in output


def test_host_alias_selects_only_the_native_platform() -> None:
    output = run_build_dry_run("--release-only", "host")
    expected = f"out/{native_platform_name()}/{native_architecture_name()}/release"
    assert expected in output
    for platform_name in {"macos", "linux", "windows"} - {native_platform_name()}:
        assert f"out/{platform_name}/" not in output


@pytest.mark.parametrize(
    ("component", "scope"),
    [
        ("library", "CppMcp library package only"),
        ("examples", "examples and their CppMcp library dependency"),
    ],
)
def test_build_component_selection_is_honored(
    component: str,
    scope: str,
) -> None:
    output = run_build_dry_run(
        "--component",
        component,
        "--release-only",
        "host",
    )
    assert f"Build component: {component}" in output
    assert f"Component scope: {scope}" in output
    assert "Doxygen" not in output


def test_docs_component_has_no_platform_matrix() -> None:
    output = run_build_dry_run("--component", "docs")
    assert "Build component: docs" in output
    assert "Component scope: public and contributor Doxygen only" in output
    assert "Missing-tool policy: prompt before supported installations" in output
    assert "Documentation output:" in output
    assert "out/macos/" not in output
    assert "out/linux/" not in output
    assert "out/windows/" not in output
    assert "out/aosp/" not in output


@pytest.mark.parametrize(
    ("argument", "expected_policy"),
    [
        (
            "--install-missing",
            "install supported missing tools without prompting",
        ),
        (
            "--no-install-missing",
            "fail when a required tool is missing",
        ),
    ],
)
def test_missing_tool_policy_is_selected_from_the_cli(
    argument: str,
    expected_policy: str,
) -> None:
    output = run_build_dry_run(
        argument,
        "--component",
        "library",
        "--release-only",
        "host",
    )
    assert f"Missing-tool policy: {expected_policy}" in output


@pytest.mark.parametrize(
    "arguments",
    [
        ("--component", "docs", "host"),
        ("--component", "docs", "--release-only"),
        ("--component", "unknown"),
    ],
)
def test_invalid_component_combinations_fail(
    arguments: tuple[str, ...],
) -> None:
    result = subprocess.run(
        [str(BUILD_SCRIPT), "--dry-run", "--skip-style", *arguments],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 2


def test_unknown_platform_fails_with_usage() -> None:
    result = subprocess.run(
        [str(BUILD_SCRIPT), "--dry-run", "solaris"],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 2
    assert "unknown platform or option solaris" in result.stderr


def test_native_release_prefix_matches_new_output_layout() -> None:
    assert native_release_prefix() == (
        ROOT
        / "out"
        / native_platform_name()
        / native_architecture_name()
        / "release"
    )


@pytest.mark.parametrize(
    ("profile", "expected", "unexpected"),
    [
        ("library", {"CppMcp"}, {"mcp_test_server", "notes_server"}),
        (
            "examples",
            {"CppMcp", "notes_server", "math3d_client"},
            {"mcp_test_server"},
        ),
        (
            "all",
            {"CppMcp", "mcp_test_server", "notes_server"},
            {"cppmcp_package_consumer"},
        ),
    ],
)
def test_cmake_profiles_define_target_boundaries(
    tmp_path: Path,
    profile: str,
    expected: set[str],
    unexpected: set[str],
) -> None:
    build_dir = configure_profile(tmp_path, profile)
    help_result = subprocess.run(
        ["cmake", "--build", str(build_dir), "--target", "help"],
        check=False,
        capture_output=True,
        text=True,
    )
    assert help_result.returncode == 0, help_result.stderr
    for target in expected:
        assert target in help_result.stdout
    for target in unexpected:
        assert target not in help_result.stdout


def test_all_profile_registers_native_ctest_checks(tmp_path: Path) -> None:
    build_dir = configure_profile(tmp_path, "all")
    result = subprocess.run(
        ["ctest", "--test-dir", str(build_dir), "-N"],
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stderr
    for test_name in (
        "cppmcp_server_selftest",
        "cppmcp_client_selftest",
        "cppmcp_stdio_integration",
    ):
        assert test_name in result.stdout


def test_examples_use_one_root_layout_and_one_build_option() -> None:
    """Keep every sample under examples/<project>/{server,client}."""

    expected = {
        ROOT / "examples" / "hello" / "server",
        ROOT / "examples" / "hello" / "client",
        ROOT / "examples" / "hello_universe" / "server",
        ROOT / "examples" / "hello_universe" / "client",
        ROOT / "examples" / "bash_shell" / "server",
        ROOT / "examples" / "notes" / "server",
        ROOT / "examples" / "math3d" / "server",
        ROOT / "examples" / "math3d" / "client",
        ROOT / "examples" / "console" / "client",
    }
    assert all((path / "CMakeLists.txt").is_file() for path in expected)
    # The former role-first layout (examples/server, examples/client) is gone.
    assert not (ROOT / "examples" / "server").exists()
    assert not (ROOT / "examples" / "client").exists()
    assert not (ROOT / "example").exists()
    assert not (ROOT / "docs" / "examples").exists()


def test_style_fixer_matches_the_build_gate() -> None:
    """Keep automatic style remediation discoverable and verification-backed."""

    format_script = FORMAT_SCRIPT.read_text(encoding="utf-8")
    assert os.access(FORMAT_SCRIPT, os.X_OK)
    assert "--fix" in format_script


def test_math3d_sample_asset_is_committed() -> None:
    """Keep the binary Resource available to build and package tests."""

    portrait = (
        ROOT
        / "examples"
        / "math3d"
        / "server"
        / "mcpfolder"
        / "praveen.jpeg"
    )
    data = portrait.read_bytes()
    assert data.startswith(b"\xff\xd8")
    assert data.endswith(b"\xff\xd9")
    assert len(data) == 13272
    assert hashlib.sha256(data).hexdigest() == (
        "a1e06aa102518a3dee8561891f0f33c13140020606a4aa7882addfd45316e39e"
    )


def test_cross_dependency_sources_are_checksum_pinned() -> None:
    """Pin every source archive used to build target POCO/OpenSSL packages."""

    script = DEPENDENCY_SCRIPT.read_text(encoding="utf-8")
    manifest = DEPENDENCY_MANIFEST.read_text(encoding="utf-8")
    assert 'set(CPPMCP_OPENSSL_VERSION "3.5.7")' in manifest
    assert "a8c0d28a529ca480f9f36cf5792e2cd21984552a3c8e4aa11a24aa31aeac98e8" in manifest
    assert 'set(CPPMCP_POCO_VERSION "1.15.2")' in manifest
    assert "aed7f94b3ea6a0d22f3bebaa368c76def029a5a45c9b3ea105e19e84e3530b3f" in manifest
    assert 'set(CPPMCP_ZIG_VERSION "0.16.0")' in manifest
    for digest in install_zig.ASSETS.values():
        assert digest[1] in manifest
    assert 'set(CPPMCP_ANDROID_COMMAND_LINE_TOOLS_VERSION "17.0")' in manifest
    assert "da3424ea38b72d85258174a76aa286b7d4e0b700" in manifest
    assert "625e146cf61d6b4fbdfdd9ad34105af23b0486c2" in manifest
    assert "4a0902fb473afb7ce90a0ff6181d997138a15d9c" in manifest
    assert "download_verified.cmake" in script
    assert "no-shared" in script
    assert "-DPOCO_MINIMAL_BUILD=ON" in script


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell manifest test")
def test_shell_dependency_manifest_reader_handles_multiline_values() -> None:
    command = (
        "source scripts/build_tools.sh; "
        "dependency_value CPPMCP_OPENSSL_SHA256; "
        "dependency_value CPPMCP_POCO_SHA256; "
        "dependency_value CPPMCP_ANDROID_NDK_VERSION"
    )
    result = subprocess.run(
        ["bash", "-c", command],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == [
        "a8c0d28a529ca480f9f36cf5792e2cd21984552a3c8e4aa11a24aa31aeac98e8",
        "aed7f94b3ea6a0d22f3bebaa368c76def029a5a45c9b3ea105e19e84e3530b3f",
        "28.2.13676358",
    ]


def test_vcpkg_uses_an_immutable_baseline() -> None:
    manifest = json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))
    baseline = manifest.get("builtin-baseline", "")
    assert len(baseline) == 40
    int(baseline, 16)


def test_poco_message_compiler_generates_static_header(
    tmp_path: Path,
) -> None:
    """Generate POCO's Windows logging identifiers without a Windows SDK."""

    message_source = tmp_path / "pocomsg.mc"
    message_source.write_text(
        "\n".join(
            (
                "MessageId=0x1",
                "SymbolicName=POCO_CTG_FATAL",
                "Language=English",
                "Fatal",
                ".",
                "MessageId=0x1000",
                "SymbolicName=POCO_MSG_LOG",
                "Language=English",
                "%1",
                ".",
            )
        ),
        encoding="utf-8",
    )

    assert (
        poco_message_compiler.main(
            [
                "-h",
                str(tmp_path),
                "-r",
                str(tmp_path),
                str(message_source),
            ]
        )
        == 0
    )
    header = (tmp_path / "pocomsg.h").read_text(encoding="utf-8")
    assert "#define POCO_CTG_FATAL 0x00000001L" in header
    assert "#define POCO_MSG_LOG 0x00001000L" in header
    assert (tmp_path / "pocomsg.rc").is_file()


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell installer test")
def test_missing_tool_prompt_can_be_disabled() -> None:
    command = (
        "source scripts/build_tools.sh; "
        "PATH=/usr/bin:/bin; "
        "INSTALL_MISSING_POLICY=fail; "
        "ensure_zig"
    )
    result = subprocess.run(
        ["bash", "-c", command],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert result.returncode != 0
    assert "install Zig 0.16.0 or set ZIG" in result.stderr


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell tool-resolution test")
def test_default_zig_resolution_requires_pinned_version(tmp_path: Path) -> None:
    fake_bin = tmp_path / "bin"
    fake_bin.mkdir()
    fake_zig = fake_bin / "zig"
    fake_zig.write_text(
        "#!/usr/bin/env sh\nprintf '0.15.0\\n'\n",
        encoding="utf-8",
    )
    fake_zig.chmod(0o755)

    rejected = subprocess.run(
        [
            "bash",
            "-c",
            (
                f"PATH={fake_bin!s}:/usr/bin:/bin; "
                "source scripts/build_tools.sh; "
                "resolve_zig"
            ),
        ],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert rejected.returncode != 0

    accepted = subprocess.run(
        [
            "bash",
            "-c",
            (
                f"PATH=/usr/bin:/bin; ZIG={fake_zig!s}; "
                "source scripts/build_tools.sh; "
                'resolve_zig; printf "%s" "${RESOLVED_ZIG}"'
            ),
        ],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert accepted.returncode == 0, accepted.stderr
    assert accepted.stdout == str(fake_zig)


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell NDK-resolution test")
def test_android_ndk_resolution_does_not_use_unpinned_latest(
    tmp_path: Path,
) -> None:
    sdk_root = tmp_path / "sdk"
    old_ndk = sdk_root / "ndk" / "99.0.0"
    (old_ndk / "build" / "cmake").mkdir(parents=True)
    (old_ndk / "build" / "cmake" / "android.toolchain.cmake").touch()

    missing_pinned = subprocess.run(
        [
            "bash",
            "-c",
            (
                f"HOME={tmp_path!s}/home; ANDROID_HOME={sdk_root!s}; "
                "ANDROID_SDK_ROOT=; ANDROID_NDK_HOME=; ANDROID_NDK_ROOT=; "
                "LOCALAPPDATA=; "
                "source scripts/build_tools.sh; find_android_ndk"
            ),
        ],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert missing_pinned.returncode != 0

    pinned_ndk = sdk_root / "ndk" / "28.2.13676358"
    (pinned_ndk / "build" / "cmake").mkdir(parents=True)
    (pinned_ndk / "build" / "cmake" / "android.toolchain.cmake").touch()
    resolved = subprocess.run(
        [
            "bash",
            "-c",
            (
                f"HOME={tmp_path!s}/home; ANDROID_HOME={sdk_root!s}; "
                "ANDROID_SDK_ROOT=; ANDROID_NDK_HOME=; ANDROID_NDK_ROOT=; "
                "LOCALAPPDATA=; "
                "source scripts/build_tools.sh; "
                'find_android_ndk; printf "%s" "${RESOLVED_ANDROID_NDK}"'
            ),
        ],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )
    assert resolved.returncode == 0, resolved.stderr
    assert resolved.stdout == str(pinned_ndk)


@pytest.mark.skipif(os.name == "nt", reason="POSIX shell cache test")
def test_stale_cross_compiler_metadata_resets_build_tree(
    tmp_path: Path,
) -> None:
    build_dir = tmp_path / "cross-build"
    package_dir = tmp_path / "cross-build-package-consumer"
    metadata_dir = build_dir / "CMakeFiles" / "test-version"
    metadata_dir.mkdir(parents=True)
    package_dir.mkdir()
    (build_dir / "CMakeCache.txt").write_text(
        "CMAKE_AR:FILEPATH=/expected/zig-ar.sh\n",
        encoding="utf-8",
    )
    (build_dir / ".cppmcp-build-profile").write_text(
        "expected-profile\n",
        encoding="utf-8",
    )
    (metadata_dir / "CMakeCXXCompiler.cmake").write_text(
        'set(CMAKE_AR "/usr/bin/ar")\n',
        encoding="utf-8",
    )

    command = (
        "source scripts/build_tools.sh; "
        f"prepare_cmake_build_directory {build_dir!s} "
        "'expected-profile' '/expected/zig-ar.sh' ''"
    )
    result = subprocess.run(
        ["bash", "-c", command],
        cwd=ROOT,
        check=False,
        capture_output=True,
        text=True,
    )

    assert result.returncode == 0, result.stderr
    assert "cached a different target archiver" in result.stdout
    assert not build_dir.exists()
    assert not package_dir.exists()


def test_verified_installer_host_mappings(monkeypatch: pytest.MonkeyPatch) -> None:
    cases = (
        ("Darwin", "arm64", "aarch64-macos", ("macosx", "aarch64"), "zig"),
        ("Linux", "x86_64", "x86_64-linux", ("linux", "x64"), "zig"),
        ("Windows", "AMD64", "x86_64-windows", ("windows", "x64"), "zig.exe"),
    )
    for system, machine, zig_asset, android_host, executable in cases:
        monkeypatch.setattr(install_zig.platform, "system", lambda value=system: value)
        monkeypatch.setattr(install_zig.platform, "machine", lambda value=machine: value)
        monkeypatch.setattr(
            install_android_tools.platform,
            "system",
            lambda value=system: value,
        )
        monkeypatch.setattr(
            install_android_tools.platform,
            "machine",
            lambda value=machine: value,
        )
        assert install_zig.host_asset_name() == zig_asset
        assert install_zig.zig_executable_name() == executable
        assert install_android_tools.host_identity() == android_host


def test_android_tools_selects_pinned_archive(
    monkeypatch: pytest.MonkeyPatch,
) -> None:
    monkeypatch.setattr(
        install_android_tools,
        "host_identity",
        lambda: ("windows", "x64"),
    )

    assert install_android_tools.selected_asset() == (
        "commandlinetools-win-12700392_latest.zip",
        141848100,
        "4a0902fb473afb7ce90a0ff6181d997138a15d9c",
    )
