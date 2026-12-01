// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/server/Rpc/JsonSchemaValidator.h"

#include <exception>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <string>

namespace CppMcpServer {

namespace {

// MCP defaults schemas to JSON Schema 2020-12 when no `$schema` is present and
// requires graceful rejection of dialects the implementation does not support
// (basic.md: Schema Dialect / Implementation Requirements). jsoncons implements
// the full 2020-12 vocabulary, so the only dialect gate we enforce is: accept
// an absent `$schema` (defaults to 2020-12) or an explicit 2020-12 URI, and
// reject any other declared dialect.
bool isSupportedDialect(const jsoncons::json &schema, std::string &dialect) {
  if (!schema.is_object() || !schema.contains("$schema")) {
    return true;  // Absent $schema defaults to 2020-12.
  }
  const auto &decl = schema.at("$schema");
  if (!decl.is_string()) {
    return true;  // Shape errors are reported by the meta-validation step.
  }
  dialect = decl.as<std::string>();
  return dialect == "https://json-schema.org/draft/2020-12/schema" ||
         dialect == "https://json-schema.org/draft/2020-12/schema#";
}

}  // namespace

JsonSchemaValidator::Result JsonSchemaValidator::checkSupportedFeatures(
    const jsoncons::json &schema) {
  Result result;

  // A JSON Schema is either an object or a boolean (true/false schema).
  if (!schema.is_object() && !schema.is_bool()) {
    result.ok = false;
    result.error = "$ schema must be an object or boolean";
    return result;
  }

  std::string dialect;
  if (!isSupportedDialect(schema, dialect)) {
    result.ok = false;
    result.error = "$ uses unsupported JSON Schema dialect: " + dialect;
    return result;
  }

  // Compile the schema with the full JSON Schema 2020-12 validator. A schema
  // document that is not itself a valid 2020-12 schema fails to compile and is
  // rejected at registration time, keeping runtime validation sound.
  try {
    (void)jsoncons::jsonschema::make_json_schema(schema);
  } catch (const std::exception &e) {
    result.ok = false;
    result.error =
        std::string("$ is not a valid JSON Schema 2020-12 document: ") +
        e.what();
    return result;
  }
  return result;
}

JsonSchemaValidator::Result JsonSchemaValidator::validate(
    const jsoncons::json &value, const jsoncons::json &schema) {
  Result result;

  bool failed = false;
  std::string first_error;
  auto reporter = [&](const jsoncons::jsonschema::validation_message &message)
      -> jsoncons::jsonschema::walk_result {
    if (!failed) {
      failed = true;
      // Preserve a JSON-Pointer-rooted summary (e.g. "/foo: <reason>"); an
      // empty instance location is the document root.
      const std::string loc = message.instance_location().string();
      first_error =
          (loc.empty() ? std::string("$") : loc) + ": " + message.message();
    }
    // Stop at the first error; callers only need ok/first-error semantics.
    return jsoncons::jsonschema::walk_result::abort;
  };

  try {
    auto compiled = jsoncons::jsonschema::make_json_schema(schema);
    compiled.validate(value, reporter);
  } catch (const std::exception &e) {
    // A schema that cannot compile cannot validate; surface it as an error so
    // callers do not treat malformed schemas as "valid".
    result.ok = false;
    result.error =
        std::string("invalid JSON Schema 2020-12 document: ") + e.what();
    return result;
  }

  if (failed) {
    result.ok = false;
    result.error = first_error;
  }
  return result;
}

}  // namespace CppMcpServer
