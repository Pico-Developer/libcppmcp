// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "ShellResourceTemplate.h"

namespace McpShellServerExample {

namespace {

CppMcpServer::ResourceTemplate::Params makeShellFileParams() {
  CppMcpServer::ResourceTemplate::Params params;
  // Advertised via resources/templates/list; clients fill {shellId}/{path} to
  // form a readable URI matching the FileResource shape -- server/resources.md
  // (Resource Templates).
  params.uriTemplate = "shell://{shellId}{path}";
  params.name = "shell_file";
  params.description =
      "Template for file resources in a shell (expands to "
      "shell://<shellId><absolute_path>).";
  params.mimeType = "text/plain";
  return params;
}
}  // namespace

ShellResourceTemplate::ShellResourceTemplate()
    : CppMcpServer::ResourceTemplate(makeShellFileParams()) {}

}  // namespace McpShellServerExample
