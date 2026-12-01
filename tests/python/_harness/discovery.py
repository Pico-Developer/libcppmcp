# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
"""Server discovery helper."""

from .assertions import require
from .clients import BaseClient
from .constants import PROTOCOL_VERSION


def discover_server(client: BaseClient, extra_capabilities: dict | None = None) -> None:
    """Perform server/discover and validate the response shape.

    Configures the client's per-request `_meta` identity, then calls
    `server/discover` and asserts standard fields are present.
    """
    capabilities = {"roots": {}}
    if extra_capabilities:
        capabilities.update(extra_capabilities)
    client.configure_client(capabilities)
    resp = client.request("server/discover", {})
    require("result" in resp, f"server/discover missing result: {resp}")
    result = resp["result"]
    require(result.get("resultType") == "complete", f"server/discover resultType missing: {result}")
    require(result.get("ttlMs") == 0, f"server/discover ttlMs missing: {result}")
    require(result.get("cacheScope") == "public", f"server/discover cacheScope missing: {result}")
    require(
        PROTOCOL_VERSION in result.get("supportedVersions", []),
        f"server/discover must advertise {PROTOCOL_VERSION}: {result}",
    )
    require(
        "bash" not in str(result.get("instructions", "")).lower(),
        f"generic test server must not advertise bash instructions: {resp}",
    )
    caps = result.get("capabilities", {})
    for k in ("tools", "resources", "prompts"):
        require(k in caps, f"server/discover capabilities missing {k}: {caps}")
    require("logging" not in caps, f"removed capability must not be advertised: {caps}")
    require("roots" not in caps, f"server capabilities must not advertise client-owned roots: {caps}")
    require(
        isinstance(caps.get("extensions", {}).get("io.modelcontextprotocol/tasks"), dict),
        f"server/discover must advertise the tasks extension: {caps}",
    )
