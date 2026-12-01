// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "common/MCPDefines.h"
#include "server/Rpc/RpcBase.h"

#include <map>
#include <memory>
#include <string>

namespace CppMcpServer {

/**
 * @brief Base class for MCP `completion/complete` providers.
 *
 * A provider is bound to exactly one reference: a prompt name when
 * `getRefKind() == CppMcp::CompletionRefKind::Prompt`, or a resource-template
 * URI when `getRefKind() == CppMcp::CompletionRefKind::Resource`. It answers
 * completions for any of that reference's argument names via `complete(...)`.
 *
 * Provider metadata lives behind an opaque PIMPL (`Impl`) so the public data
 * model stays independent of the layout user subclasses compile against.
 */
class CompletionProvider : public RpcBase {
 public:
  /**
   * @brief Immutable construction parameters for a CompletionProvider.
   *
   * Inherits the shared MCP fields from `RpcBase::Param`; the provider's
   * reference value is the inherited `name` (a prompt name for Prompt kind, or
   * a resource-template URI for Resource kind), and `kind` selects which.
   * `title`/`icons`/`_meta` are unused by completions. Subclasses fill a
   * `Params` value in their constructor and pass it to the base constructor; a
   * provider is immutable once constructed.
   */
  struct Params : RpcBase::Param {
    /** Whether inherited `name` denotes a Prompt or Resource Template. */
    CppMcp::CompletionRefKind kind = CppMcp::CompletionRefKind::Prompt;
  };

  /**
   * @brief Constructs an immutable Completion provider definition.
   * @param params Complete provider metadata and reference kind.
   */
  explicit CompletionProvider(Params params);
  /** @brief Releases Completion provider metadata. */
  ~CompletionProvider() override;

  /**
   * @brief Gets the reference kind this provider serves.
   * @return Prompt or Resource reference kind.
   */
  CppMcp::CompletionRefKind getRefKind() const;
  /**
   * @brief Gets the prompt name or resource-template URI this provider serves.
   * @return Immutable reference value.
   */
  const std::string &getReference() const;

  /**
   * @brief Produces completion candidates for one argument of this reference.
   * @param principal_key Owner/principal key for the current stateless request.
   * @param argument_name Name of the argument being completed.
   * @param argument_value Current partial value typed by the user.
   * @param context_arguments Already-resolved arguments
   * (`params.context.arguments`), an object map (may be empty).
   * @return Candidate completions; the handler caps `values` at 100.
   */
  virtual CppMcp::CompletionResult complete(
      const std::string &principal_key, const std::string &argument_name,
      const std::string &argument_value,
      const std::map<std::string, std::string> &context_arguments) = 0;

  /**
   * @brief Builds the stable object-rule key for a completion reference.
   *
   * Completions are addressed by a `kind` + reference value (a prompt name or a
   * resource-template URI), so the rate-limit key namespaces the value by kind
   * (e.g. `ref/prompt:summarize`) to avoid collisions between the two surfaces.
   * An empty `ref_value` yields an empty key (no rule). Used at request time,
   * where only the raw reference fields are available.
   * @param kind Reference kind.
   * @param ref_value Prompt name or resource-template URI.
   * @return Stable namespaced key, or empty when `ref_value` is empty.
   */
  static std::string objectKey(CppMcp::CompletionRefKind kind,
                               const std::string &ref_value);

  /**
   * @brief Builds the object-rule key from a provider instance.
   *
   * Overload for register/unregister time: selects the prompt name or resource
   * URI by the provider's kind and forwards to the primitive above, so both the
   * provider side and the request side produce identical keys.
   * @param provider Provider to inspect.
   * @return Stable namespaced object key.
   */
  static std::string objectKey(const CompletionProvider &provider);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace CppMcpServer
