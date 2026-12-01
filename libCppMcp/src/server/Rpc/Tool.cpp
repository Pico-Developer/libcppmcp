// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "server/Rpc/Tool.h"

#include "private/server/Rpc/ToolSchema.h"

#include <utility>

namespace CppMcpServer {

class Tool::Impl {
 public:
  explicit Impl(Tool::Params &params)
      : input_schema_jsonObj_(params.inputSchema_jsonObj),
        output_schema_jsonObj_(params.outputSchema_jsonObj),
        annotations_(params.annotations),
        task_support_(params.taskSupport) {}

  const std::string &getInputSchemaJsonObj() const {
    return input_schema_jsonObj_;
  }
  const std::optional<std::string> &getOutputSchemaJsonObj() const {
    return output_schema_jsonObj_;
  }
  const CppMcp::ToolAnnotations &getAnnotations() const { return annotations_; }
  std::optional<CppMcp::TaskSupport> getTaskSupport() const {
    return task_support_;
  }

 private:
  std::string input_schema_jsonObj_;
  std::optional<std::string> output_schema_jsonObj_;
  CppMcp::ToolAnnotations annotations_;
  std::optional<CppMcp::TaskSupport> task_support_;
};

Tool::Tool(Params params)
    : RpcBase(std::move(params)), impl_(std::make_unique<Impl>(params)) {
  (void)parseToolInputSchema(impl_->getInputSchemaJsonObj());
  (void)parseToolOutputSchema(impl_->getOutputSchemaJsonObj());
}

Tool::~Tool() = default;

const std::string &Tool::getInputSchemaJsonObj() const {
  return impl_->getInputSchemaJsonObj();
}
const std::optional<std::string> &Tool::getOutputSchemaJsonObj() const {
  return impl_->getOutputSchemaJsonObj();
}
const CppMcp::ToolAnnotations &Tool::getAnnotations() const {
  return impl_->getAnnotations();
}
std::optional<CppMcp::TaskSupport> Tool::getTaskSupport() const {
  return impl_->getTaskSupport();
}

bool Tool::cancel(const std::string &stream_key,
                  const CppMcp::RequestId &request_id) {
  (void)stream_key;
  (void)request_id;
  return false;
}

}  // namespace CppMcpServer
