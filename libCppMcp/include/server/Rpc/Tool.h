// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "common/MRTR.h"
#include "server/Rpc/RpcBase.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace CppMcpServer {

/**
 * @brief Base class for all MCP Tools.
 *
 * Tools are exposed capabilities that the LLM can discover and invoke through
 * stateless MCP `tools/call` requests, returning structured JSON results.
 *
 * Tool implementations should be safe to call concurrently unless the server
 * explicitly serializes calls (this server does not).
 *
 * Tool metadata lives behind an opaque PIMPL (`Impl`) so the MCP data model can
 * evolve without changing the layout user subclasses compile against.
 */
class Tool : public RpcBase {
 public:
  /**
   * @brief Immutable construction parameters for a Tool.
   *
   * Inherits the shared MCP fields (name, description, title, icons, `_meta`,
   * rate-limit rule) from `RpcBase::Param` and adds the Tool-specific fields.
   * `name` and `inputSchema` are required by the spec; the rest are optional
   * and omitted from `tools/list` when left at their defaults. Subclasses fill
   * a `Params` value in their constructor and pass it to the base `Tool`
   * constructor; a Tool is immutable once constructed.
   */
  struct Params : RpcBase::Param {
    /**
     * Required JSON Schema object describing `tools/call` arguments.
     *
     * Serialize the schema with any JSON library. The default `{}` is treated
     * as the closed no-argument object schema. Every other schema must declare
     * root `type: "object"` and be valid JSON Schema 2020-12.
     */
    std::string inputSchema_jsonObj = "{}";
    /**
     * Optional JSON Schema object describing `structuredContent`.
     *
     * Serialize the schema with any JSON library. When present, it is parsed
     * and validated once during construction.
     */
    std::optional<std::string> outputSchema_jsonObj;
    /** Optional behavioral hints serialized once at construction. */
    CppMcp::ToolAnnotations annotations;
    /** Optional task-augmented execution policy. */
    std::optional<CppMcp::TaskSupport> taskSupport;
  };

  /**
   * @brief Constructs an immutable Tool definition.
   * @param params Complete Tool metadata and schemas.
   */
  explicit Tool(Params params);
  /** @brief Releases Tool metadata. */
  ~Tool() override;

  // Title, icons, and `_meta` getters are inherited from RpcBase
  // (getTitle/getIcons/getMetaJsonObj).

  /**
   * @brief Gets the JSON schema defining the expected arguments for the tool.
   * @return Immutable input JSON Schema object.
   */
  const std::string &getInputSchemaJsonObj() const;

  /**
   * @brief Gets an optional JSON schema describing structured outputs.
   *
   * Maps to MCP Tool field `outputSchema` (optional).
   * @return Immutable output JSON Schema, or nullopt when unset.
   */
  const std::optional<std::string> &getOutputSchemaJsonObj() const;

  /**
   * @brief Returns typed Tool behavior annotations.
   * @return Immutable optional Tool behavior hints.
   */
  const CppMcp::ToolAnnotations &getAnnotations() const;

  /**
   * @brief Gets the tool's task-support setting, if any.
   *
   * Maps to the MCP Tool `execution.taskSupport` field. Absent when the tool
   * did not opt into tasks (the `execution` object is then omitted from
   * tools/list responses).
   * @return Task support mode, or nullopt when Tasks are unsupported.
   */
  std::optional<CppMcp::TaskSupport> getTaskSupport() const;

  /**
   * @brief Executes the tool's core logic.
   *
   * `arguments_jsonObj` contains one serialized JSON object produced by the
   * caller's JSON library. `InputContext` carries request identity, MRTR retry
   * state, and the client capability snapshot. Return a completed
   * `CallToolResult` or an `InputRequiredResult` to request additional client
   * input.
   * @param ctx Per-call execution context.
   * @param arguments_jsonObj Complete serialized Tool argument object.
   * @return Completed Tool result or MRTR continuation request.
   */
  virtual std::variant<CppMcp::CallToolResult, CppMcp::InputRequiredResult>
  execute(const CppMcp::InputContext &ctx,
          const std::string &arguments_jsonObj) = 0;

  /**
   * @brief Request cooperative cancellation of a specific JSON-RPC request.
   *
   * Default implementation is a no-op and returns false.
   * @param stream_key Response stream key for an ordinary in-flight call;
   * empty for Task cancellation.
   * @param request_id Original JSON-RPC id, or Task id for Task cancellation.
   * @return True when this Tool accepted the cancellation request.
   */
  virtual bool cancel(const std::string &stream_key,
                      const CppMcp::RequestId &request_id);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
