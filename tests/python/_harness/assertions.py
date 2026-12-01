# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Assertion and error helpers for test harness."""


class TestFailure(RuntimeError):
    """Exception raised by test assertion helpers on failure."""

    __test__ = False


def require(cond: bool, msg: str) -> None:
    """Assert a condition; raise TestFailure with msg if false."""
    if not cond:
        raise TestFailure(msg)


def require_rpc_error(resp: dict, code: int) -> None:
    """Assert a JSON-RPC response has the given error code."""
    err = resp.get("error", {})
    require(err.get("code") == code, f"Expected JSON-RPC error {code}, got: {resp}")
