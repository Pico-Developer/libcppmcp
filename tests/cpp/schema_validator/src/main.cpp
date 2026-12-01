// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/MCPJson.h"

#include <fstream>
#include <iostream>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

using CompiledSchema = jsoncons::jsonschema::json_schema<jsoncons::json>;

class SchemaValidator {
 public:
  explicit SchemaValidator(const std::string &schema_path) {
    std::ifstream input(schema_path);
    if (!input) {
      throw std::runtime_error("cannot open schema: " + schema_path);
    }
    root_schema_ = jsoncons::json::parse(input);
    if (!root_schema_.is_object() || !root_schema_.contains("$schema") ||
        !root_schema_.contains("$defs") || !root_schema_["$defs"].is_object()) {
      throw std::runtime_error("schema is missing $schema or $defs");
    }
  }

  jsoncons::json validate(const std::string &type_name,
                          const jsoncons::json &instance) {
    jsoncons::json response(jsoncons::json_object_arg);
    jsoncons::json errors(jsoncons::json_array_arg);
    try {
      const CompiledSchema &schema = schemaFor(type_name);
      auto reporter =
          [&errors](const jsoncons::jsonschema::validation_message &message)
          -> jsoncons::jsonschema::walk_result {
        jsoncons::json error(jsoncons::json_object_arg);
        error["instanceLocation"] = message.instance_location().string();
        error["schemaLocation"] = message.schema_location().string();
        error["message"] = message.message();
        errors.push_back(std::move(error));
        return jsoncons::jsonschema::walk_result::advance;
      };
      schema.validate(instance, reporter);
      response["ok"] = errors.empty();
    } catch (const std::exception &error) {
      response["ok"] = false;
      jsoncons::json item(jsoncons::json_object_arg);
      item["instanceLocation"] = "";
      item["schemaLocation"] = "";
      item["message"] = error.what();
      errors.push_back(std::move(item));
    }
    response["type"] = type_name;
    response["errors"] = std::move(errors);
    return response;
  }

 private:
  const CompiledSchema &schemaFor(const std::string &type_name) {
    auto existing = compiled_schemas_.find(type_name);
    if (existing != compiled_schemas_.end()) {
      return *existing->second;
    }

    const jsoncons::json &definitions = root_schema_["$defs"];
    if (!definitions.contains(type_name)) {
      throw std::invalid_argument("unknown schema definition: " + type_name);
    }

    jsoncons::json wrapper = definitions[type_name];
    wrapper["$schema"] = root_schema_["$schema"];
    wrapper["$defs"] = definitions;
    auto compiled = std::make_unique<CompiledSchema>(
        jsoncons::jsonschema::make_json_schema(std::move(wrapper)));
    const CompiledSchema &schema = *compiled;
    compiled_schemas_[type_name] = std::move(compiled);
    return schema;
  }

  jsoncons::json root_schema_;
  std::map<std::string, std::unique_ptr<CompiledSchema>> compiled_schemas_;
};

std::string schemaPathFromArgs(int argc, char **argv) {
  for (int index = 1; index + 1 < argc; ++index) {
    if (std::string(argv[index]) == "--schema") {
      return argv[index + 1];
    }
  }
  return {};
}

}  // namespace

int main(int argc, char **argv) {
  const std::string schema_path = schemaPathFromArgs(argc, argv);
  if (schema_path.empty()) {
    std::cerr << "usage: mcp_schema_validator --schema <schema.json>\n";
    return 2;
  }

  try {
    SchemaValidator validator(schema_path);
    std::string line;
    while (std::getline(std::cin, line)) {
      if (line.empty()) {
        continue;
      }
      jsoncons::json response(jsoncons::json_object_arg);
      const std::optional<jsoncons::json> request = CppMcp::parseJson(line);
      if (!request.has_value() || !request->is_object() ||
          !request->contains("type") || !(*request)["type"].is_string() ||
          !request->contains("instance")) {
        response["ok"] = false;
        response["type"] = "";
        jsoncons::json errors(jsoncons::json_array_arg);
        jsoncons::json error(jsoncons::json_object_arg);
        error["instanceLocation"] = "";
        error["schemaLocation"] = "";
        error["message"] = "invalid validator request";
        errors.push_back(std::move(error));
        response["errors"] = std::move(errors);
      } else {
        response = validator.validate((*request)["type"].as<std::string>(),
                                      (*request)["instance"]);
      }
      std::cout << CppMcp::dumpCompact(response) << '\n' << std::flush;
    }
  } catch (const std::exception &error) {
    std::cerr << "schema validator startup failed: " << error.what() << '\n';
    return 2;
  }
  return 0;
}
