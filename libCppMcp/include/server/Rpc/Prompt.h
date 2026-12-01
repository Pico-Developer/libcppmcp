// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MRTR.h"
#include "server/Rpc/RpcBase.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace CppMcpServer {

/**
 * @brief Base class for MCP Prompts.
 *
 * Prompts are pre-defined conversational templates or instructions
 * that a client can fetch to guide an LLM interaction.
 *
 * This server expects `get()` to return an object compatible with MCP
 * `prompts/get`, typically:
 * - `description`: string
 * - `messages`: array of `{ role, content }`
 *
 * Prompt metadata lives behind an opaque PIMPL (`Impl`) to keep the public data
 * model independent of the layout user subclasses compile against.
 */
class Prompt : public RpcBase {
 public:
  /**
   * @brief Represents an argument required or accepted by a Prompt.
   */
  struct PromptArgument {
    /**
     * The name of the argument.
     */
    std::string name;
    /**
     * The description of the argument.
     */
    std::string description;
    /**
     * Whether this argument is mandatory; default prevents nondeterministic
     * list output.
     */
    bool required = false;
    /**
     * Optional human-readable display title for the argument.
     */
    std::string title;
  };

  /**
   * @brief Immutable construction parameters for a Prompt.
   *
   * `name` is required; the remaining fields are optional. `arguments`
   * subsumes the previous incremental `addArgument` API -- fill the vector in
   * one shot. Subclasses fill a `Params` value in their constructor and pass it
   * to the base `Prompt` constructor; a Prompt is immutable once constructed.
   */
  struct Params : RpcBase::Param {
    /** Prompt argument definitions emitted by `prompts/list`. */
    std::vector<PromptArgument> arguments;
  };

  /**
   * @brief Constructs an immutable Prompt definition.
   * @param params Complete Prompt metadata and arguments.
   */
  explicit Prompt(Params params);
  /** @brief Releases Prompt metadata. */
  ~Prompt() override;

  /**
   * @brief Gets the list of arguments accepted by this prompt.
   * @return A constant reference to the vector of `PromptArgument`s.
   */
  const std::vector<PromptArgument> &getArguments() const;
  // Title, icons, and `_meta` getters are inherited from RpcBase
  // (getTitle/getIcons/getMetaJsonObj).

  /**
   * @brief Resolves the prompt for `prompts/get`.
   *
   * Prompt arguments are string-valued by the MCP schema and are passed as an
   * owned standard map. `InputContext` carries request identity, MRTR retry
   * state, and the client capability snapshot. Return a completed
   * `GetPromptResult` or an `InputRequiredResult`.
   * @param ctx Per-call input context.
   * @param arguments Validated Prompt argument strings.
   * @return Generated Prompt result or MRTR continuation request.
   */
  virtual std::variant<CppMcp::GetPromptResult, CppMcp::InputRequiredResult>
  get(const CppMcp::InputContext &ctx,
      const std::map<std::string, std::string> &arguments) = 0;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
