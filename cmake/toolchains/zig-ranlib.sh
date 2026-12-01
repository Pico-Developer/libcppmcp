#!/usr/bin/env bash
# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

exec "${CPPMCP_ZIG_EXECUTABLE:-zig}" ranlib "$@"
