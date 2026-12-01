// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "client/MCPClient.h"
#include "client/helper/DiscoveryEventHelper.h"
#include "client/helper/ResourcesEventHelper.h"
#include "client/helper/TasksEventHelper.h"
#include "client/helper/ToolsEventHelper.h"

#include <Poco/Dynamic/Var.h>
#include <Poco/Exception.h>
#include <Poco/JSON/Array.h>
#include <Poco/JSON/Object.h>
#include <Poco/JSON/Parser.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr const char *kPortraitUri = "math3d://assets/praveen.jpeg";
constexpr std::size_t kLargeDimension = 32;

enum class Step : std::uint8_t {
  Discovery,
  ListTools,
  AddNumbers,
  MultiplyNumbers,
  Multiply4x4,
  TransformVector,
  StartLargeMultiply,
  PollLargeMultiply,
  ListResources,
  ReadPortrait,
};

struct Operation {
  Step step;
};

Poco::JSON::Array::Ptr matrix4x4(
    const std::array<std::array<double, 4>, 4> &values) {
  Poco::JSON::Array::Ptr matrix = new Poco::JSON::Array;
  for (const auto &row_values : values) {
    Poco::JSON::Array::Ptr row = new Poco::JSON::Array;
    for (double value : row_values) {
      row->add(value);
    }
    matrix->add(row);
  }
  return matrix;
}

Poco::JSON::Array::Ptr diagonalMatrix(std::size_t size, double diagonal) {
  Poco::JSON::Array::Ptr matrix = new Poco::JSON::Array;
  for (std::size_t row_index = 0; row_index < size; ++row_index) {
    Poco::JSON::Array::Ptr row = new Poco::JSON::Array;
    for (std::size_t column_index = 0; column_index < size; ++column_index) {
      row->add(row_index == column_index ? diagonal : 0.0);
    }
    matrix->add(row);
  }
  return matrix;
}

Poco::JSON::Array::Ptr filledMatrix(std::size_t size, double value) {
  Poco::JSON::Array::Ptr matrix = new Poco::JSON::Array;
  for (std::size_t row_index = 0; row_index < size; ++row_index) {
    Poco::JSON::Array::Ptr row = new Poco::JSON::Array;
    for (std::size_t column_index = 0; column_index < size; ++column_index) {
      row->add(value);
    }
    matrix->add(row);
  }
  return matrix;
}

bool nearlyEqual(double left, double right) {
  return std::fabs(left - right) <= 1e-9;
}

std::string stringify(const Poco::JSON::Object &value) {
  std::ostringstream stream;
  value.stringify(stream);
  return stream.str();
}

std::string jsonObject(const Poco::JSON::Object &value) {
  return stringify(value);
}

std::optional<Poco::JSON::Object::Ptr> parseObject(
    const std::string &serialized) {
  try {
    Poco::JSON::Parser parser;
    Poco::Dynamic::Var value = parser.parse(serialized);
    if (value.type() != typeid(Poco::JSON::Object::Ptr)) {
      return std::nullopt;
    }
    return value.extract<Poco::JSON::Object::Ptr>();
  } catch (const Poco::Exception &) {
    return std::nullopt;
  }
}

std::optional<Poco::JSON::Object::Ptr> structuredContent(
    const CppMcpClient::ClientEvent &event) {
  // Raw alternative: parse event.data_jsonval and navigate to
  // response.result.structuredContent manually. ToolsEventHelper validates the
  // standard tools/call result first and returns an owned typed result.
  const std::optional<CppMcp::CallToolResult> result =
      CppMcpClient::ToolsEventHelper::callResult(event);
  if (!result.has_value() || !result->structuredContent_jsonval.has_value()) {
    return std::nullopt;
  }
  return parseObject(*result->structuredContent_jsonval);
}

std::optional<double> numberMember(const Poco::JSON::Object::Ptr &object,
                                   const std::string &name) {
  if (object.isNull() || !object->has(name)) {
    return std::nullopt;
  }
  const Poco::Dynamic::Var value = object->get(name);
  if (!value.isNumeric()) {
    return std::nullopt;
  }
  return value.convert<double>();
}

std::optional<double> numberElement(const Poco::JSON::Array::Ptr &array,
                                    std::size_t index) {
  if (array.isNull() || index >= array->size()) {
    return std::nullopt;
  }
  const Poco::Dynamic::Var value = array->get(static_cast<unsigned int>(index));
  if (!value.isNumeric()) {
    return std::nullopt;
  }
  return value.convert<double>();
}

std::optional<double> matrixElement(const Poco::JSON::Array::Ptr &matrix,
                                    std::size_t row, std::size_t column) {
  if (matrix.isNull() || row >= matrix->size()) {
    return std::nullopt;
  }
  return numberElement(matrix->getArray(static_cast<unsigned int>(row)),
                       column);
}

class Math3DClientApplication {
 public:
  Math3DClientApplication(int argc, char **argv)
      : client_(makeCreateInfo(argc, argv, this)) {}

  int run() {
    client_.start();
    poll_thread_ = std::thread(&Math3DClientApplication::pollLoop, this);
    if (client_.discover(&discovery_) == 0) {
      fail("The client did not start.");
    }

    {
      std::unique_lock<std::mutex> lock(mutex_);
      const bool completed = condition_.wait_for(
          lock, std::chrono::seconds(30), [this]() { return finished_; });
      if (!completed) {
        lock.unlock();
        fail("Timed out waiting for the sample workflow.");
      }
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      poll_stop_ = true;
      condition_.notify_all();
    }
    if (poll_thread_.joinable()) {
      poll_thread_.join();
    }
    client_.stop();

    if (exit_code_.load() == 0) {
      std::cout << stringify(summary_) << '\n';
    }
    return exit_code_.load();
  }

  void onEvent(CppMcpClient::MCPClient &client,
               const CppMcpClient::ClientEvent &event) {
    switch (event.type) {
      case CppMcpClient::ClientEventType::Discovery:
        handleDiscovery(client, event);
        return;
      case CppMcpClient::ClientEventType::RequestCompleted:
        handleCompleted(client, event);
        return;
      case CppMcpClient::ClientEventType::TransportError:
      case CppMcpClient::ClientEventType::RequestFailed:
      case CppMcpClient::ClientEventType::RequestTimedOut:
      case CppMcpClient::ClientEventType::RequestCancelled:
        fail("Client operation failed: " + event.data_jsonval);
        return;
      case CppMcpClient::ClientEventType::Started:
      case CppMcpClient::ClientEventType::Stopped:
      case CppMcpClient::ClientEventType::ToolsListChanged:
      case CppMcpClient::ClientEventType::PromptsListChanged:
      case CppMcpClient::ClientEventType::ResourcesListChanged:
      case CppMcpClient::ClientEventType::ResourceUpdated:
      case CppMcpClient::ClientEventType::Progress:
      case CppMcpClient::ClientEventType::LogMessage:
      case CppMcpClient::ClientEventType::TaskUpdated:
      case CppMcpClient::ClientEventType::GenericNotification:
      case CppMcpClient::ClientEventType::SubscriptionStarted:
      case CppMcpClient::ClientEventType::SamplingRequest:
      case CppMcpClient::ClientEventType::ElicitationRequest:
      case CppMcpClient::ClientEventType::RootsRequest:
      case CppMcpClient::ClientEventType::CustomRequest:
        return;
    }
  }

 private:
  static CppMcpClient::ClientCreateInfo makeCreateInfo(
      int argc, char **argv, Math3DClientApplication *application) {
    CppMcpClient::ClientCreateInfo info;
    info.implementation.name = "math3d-sample-client";
    info.implementation.version = "1.0.0";
    info.capabilities.extensions_jsonObj[CppMcp::kExtensionTasks] =
        std::string("{}");
    info.eventThreadCount = 1;

    if (argc >= 3 && std::string(argv[1]) == "--http") {
      info.transportKind = CppMcp::TransportKind::StreamableHttp;
      info.serverUrl = argv[2];
    } else if (argc >= 3 && std::string(argv[1]) == "--stdio") {
      info.transportKind = CppMcp::TransportKind::Stdio;
      for (int index = 2; index < argc; ++index) {
        info.command.emplace_back(argv[index]);
      }
    } else {
      std::cerr << "Usage:\n"
                << "  math3d_client --http http://127.0.0.1:8080/mcp\n"
                << "  math3d_client --stdio /path/to/math3d_server --stdio\n";
      std::exit(2);
    }

    info.eventCallback =
        std::bind(&Math3DClientApplication::onEvent, application,
                  std::placeholders::_1, std::placeholders::_2);
    return info;
  }

  void handleDiscovery(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
    if (CppMcpClient::DiscoveryEventHelper::serverName(event) !=
            "math3d-server" ||
        !CppMcpClient::DiscoveryEventHelper::hasCapability(event, "tools") ||
        !CppMcpClient::DiscoveryEventHelper::hasCapability(event,
                                                           "resources") ||
        !CppMcpClient::DiscoveryEventHelper::hasExtension(
            event, CppMcp::kExtensionTasks)) {
      fail("Discovery did not advertise the expected 3D math capabilities.");
      return;
    }
    summary_.set("server", "math3d-server");
    if (client.listTools(&list_tools_) == 0) {
      fail("Unable to request tools/list.");
    }
  }

  void handleCompleted(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
    const Operation *operation = static_cast<const Operation *>(event.userData);
    if (operation == nullptr) {
      fail("A request completed without its workflow tag.");
      return;
    }
    switch (operation->step) {
      case Step::Discovery:
        fail("Discovery was delivered as the wrong event type.");
        return;
      case Step::ListTools:
        handleTools(client, event);
        return;
      case Step::AddNumbers:
        handleAdditionResult(client, event);
        return;
      case Step::MultiplyNumbers:
        handleMultiplicationResult(client, event);
        return;
      case Step::Multiply4x4:
        handle4x4Result(client, event);
        return;
      case Step::TransformVector:
        handleVectorResult(client, event);
        return;
      case Step::StartLargeMultiply:
        handleTaskCreated(event);
        return;
      case Step::PollLargeMultiply:
        handleTaskPoll(client, event);
        return;
      case Step::ListResources:
        handleResources(client, event);
        return;
      case Step::ReadPortrait:
        handlePortrait(event);
        return;
    }
  }

  void handleTools(CppMcpClient::MCPClient &client,
                   const CppMcpClient::ClientEvent &event) {
    // Raw alternative: parse event.data_jsonval and iterate result.tools.
    // ToolsEventHelper validates every ToolDefinition before returning names.
    const std::vector<std::string> tool_names =
        CppMcpClient::ToolsEventHelper::names(event);
    const std::set<std::string> names(tool_names.begin(), tool_names.end());
    const std::set<std::string> expected = {
        "add_numbers", "matrix_multiply", "multiply_matrices_4x4",
        "multiply_numbers", "transform_vector"};
    if (names != expected) {
      fail("tools/list did not return the expected 3D math tools.");
      return;
    }
    const std::optional<CppMcp::ToolDefinition> large_tool =
        CppMcpClient::ToolsEventHelper::find(event, "matrix_multiply");
    if (!large_tool.has_value() ||
        large_tool->taskSupport != CppMcp::TaskSupport::Required) {
      fail("matrix_multiply did not require task execution.");
      return;
    }

    Poco::JSON::Object arguments;
    arguments.set("left", 7);
    arguments.set("right", 5);
    if (client.callTool("add_numbers", jsonObject(arguments), &add_numbers_) ==
        0) {
      fail("Unable to call add_numbers.");
    }
  }

  void handleAdditionResult(CppMcpClient::MCPClient &client,
                            const CppMcpClient::ClientEvent &event) {
    // Because this structured content is a small object, an application that
    // does not otherwise need a JSON library could include
    // "common/helper/JsonHelper.h" and use:
    // const auto call = CppMcpClient::ToolsEventHelper::callResult(event);
    // const auto result =
    //     call.has_value() && call->structuredContent_jsonval.has_value()
    //         ? CppMcp::JsonHelper::numberMember(
    //               *call->structuredContent_jsonval, "result")
    //         : std::nullopt;
    // This sample already uses POCO for matrices, so it reuses that parser.
    const std::optional<Poco::JSON::Object::Ptr> structured =
        structuredContent(event);
    const std::optional<double> result =
        structured.has_value() ? numberMember(*structured, "result")
                               : std::nullopt;
    if (CppMcpClient::ToolsEventHelper::isToolError(event) ||
        !result.has_value() || !nearlyEqual(*result, 12.0)) {
      fail("The scalar addition result was incorrect.");
      return;
    }
    summary_.set("addNumbers", true);

    Poco::JSON::Object arguments;
    arguments.set("left", 6);
    arguments.set("right", 7);
    if (client.callTool("multiply_numbers", jsonObject(arguments),
                        &multiply_numbers_) == 0) {
      fail("Unable to call multiply_numbers.");
    }
  }

  void handleMultiplicationResult(CppMcpClient::MCPClient &client,
                                  const CppMcpClient::ClientEvent &event) {
    // CppMcp::JsonHelper::numberMember(...) is the simpler alternative for
    // this one scalar "result" field. POCO remains useful for later matrices.
    const std::optional<Poco::JSON::Object::Ptr> structured =
        structuredContent(event);
    const std::optional<double> result =
        structured.has_value() ? numberMember(*structured, "result")
                               : std::nullopt;
    if (CppMcpClient::ToolsEventHelper::isToolError(event) ||
        !result.has_value() || !nearlyEqual(*result, 42.0)) {
      fail("The scalar multiplication result was incorrect.");
      return;
    }
    summary_.set("multiplyNumbers", true);

    Poco::JSON::Object arguments;
    arguments.set(
        "left",
        matrix4x4({{{1, 0, 0, 1}, {0, 1, 0, 2}, {0, 0, 1, 3}, {0, 0, 0, 1}}}));
    arguments.set(
        "right",
        matrix4x4({{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {0, 0, 0, 1}}}));
    if (client.callTool("multiply_matrices_4x4", jsonObject(arguments),
                        &multiply_4x4_) == 0) {
      fail("Unable to call multiply_matrices_4x4.");
    }
  }

  void handle4x4Result(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
    // JsonHelper can return "product" as memberJsonVal(), but validating and
    // indexing a nested matrix is clearer with the application JSON library.
    const std::optional<Poco::JSON::Object::Ptr> structured =
        structuredContent(event);
    const Poco::JSON::Array::Ptr product =
        structured.has_value() ? (*structured)->getArray("product")
                               : Poco::JSON::Array::Ptr();
    if (CppMcpClient::ToolsEventHelper::isToolError(event) ||
        product.isNull() || product->size() != 4 ||
        !nearlyEqual(matrixElement(product, 0, 0).value_or(0.0), 2.0) ||
        !nearlyEqual(matrixElement(product, 0, 3).value_or(0.0), 1.0) ||
        !nearlyEqual(matrixElement(product, 1, 1).value_or(0.0), 3.0) ||
        !nearlyEqual(matrixElement(product, 1, 3).value_or(0.0), 2.0) ||
        !nearlyEqual(matrixElement(product, 2, 2).value_or(0.0), 4.0) ||
        !nearlyEqual(matrixElement(product, 2, 3).value_or(0.0), 3.0)) {
      fail("The 4x4 multiplication result was incorrect.");
      return;
    }
    summary_.set("multiply4x4", true);

    Poco::JSON::Array::Ptr vector = new Poco::JSON::Array;
    vector->add(1);
    vector->add(2);
    vector->add(3);
    vector->add(1);
    Poco::JSON::Object arguments;
    arguments.set(
        "matrix",
        matrix4x4({{{1, 0, 0, 1}, {0, 1, 0, 2}, {0, 0, 1, 3}, {0, 0, 0, 1}}}));
    arguments.set("vector", vector);
    if (client.callTool("transform_vector", jsonObject(arguments),
                        &transform_vector_) == 0) {
      fail("Unable to call transform_vector.");
    }
  }

  void handleVectorResult(CppMcpClient::MCPClient &client,
                          const CppMcpClient::ClientEvent &event) {
    const std::optional<Poco::JSON::Object::Ptr> structured =
        structuredContent(event);
    const Poco::JSON::Array::Ptr vector =
        structured.has_value() ? (*structured)->getArray("vector")
                               : Poco::JSON::Array::Ptr();
    if (CppMcpClient::ToolsEventHelper::isToolError(event) || vector.isNull() ||
        vector->size() != 4 ||
        !nearlyEqual(numberElement(vector, 0).value_or(0.0), 2.0) ||
        !nearlyEqual(numberElement(vector, 1).value_or(0.0), 4.0) ||
        !nearlyEqual(numberElement(vector, 2).value_or(0.0), 6.0) ||
        !nearlyEqual(numberElement(vector, 3).value_or(0.0), 1.0)) {
      fail("The transformed vector was incorrect.");
      return;
    }
    summary_.set("transformVector", true);

    Poco::JSON::Object arguments;
    arguments.set("left", diagonalMatrix(kLargeDimension, 2.0));
    arguments.set("right", filledMatrix(kLargeDimension, 1.0));
    if (client.callTool("matrix_multiply", jsonObject(arguments),
                        &start_large_) == 0) {
      fail("Unable to call matrix_multiply.");
    }
  }

  void handleTaskCreated(const CppMcpClient::ClientEvent &event) {
    // Raw alternative: parse event.data_jsonval and read result.taskId/status.
    // TasksEventHelper validates the complete task-created response.
    if (!CppMcpClient::TasksEventHelper::isTaskCreated(event)) {
      fail("Large matrix multiplication did not create a task.");
      return;
    }
    const std::optional<std::string> task_id =
        CppMcpClient::TasksEventHelper::taskId(event);
    if (!task_id.has_value()) {
      fail("The created task had no taskId.");
      return;
    }
    summary_.set("taskCreated", true);
    schedulePoll(*task_id, std::chrono::milliseconds(20));
  }

  void handleTaskPoll(CppMcpClient::MCPClient &client,
                      const CppMcpClient::ClientEvent &event) {
    const std::optional<std::string> status =
        CppMcpClient::TasksEventHelper::status(event);
    const std::optional<std::string> task_id =
        CppMcpClient::TasksEventHelper::taskId(event);
    if (!status.has_value() || !task_id.has_value()) {
      fail("tasks/get returned malformed task data.");
      return;
    }
    if (*status == "working") {
      const std::int64_t interval =
          CppMcpClient::TasksEventHelper::pollIntervalMs(event).value_or(100);
      schedulePoll(*task_id, std::chrono::milliseconds(interval));
      return;
    }
    if (*status != "completed") {
      fail("Large matrix task ended with status " + *status + ".");
      return;
    }

    const std::optional<std::string> tool_result =
        CppMcpClient::TasksEventHelper::taskResultJsonObj(event);
    const std::optional<Poco::JSON::Object::Ptr> parsed_result =
        tool_result.has_value() ? parseObject(*tool_result) : std::nullopt;
    const Poco::JSON::Object::Ptr structured =
        parsed_result.has_value()
            ? (*parsed_result)->getObject("structuredContent")
            : Poco::JSON::Object::Ptr();
    const Poco::JSON::Array::Ptr product =
        structured.isNull() ? Poco::JSON::Array::Ptr()
                            : structured->getArray("product");
    if (product.isNull() || product->size() != kLargeDimension ||
        !nearlyEqual(matrixElement(product, 0, 0).value_or(0.0), 2.0) ||
        !nearlyEqual(
            matrixElement(product, kLargeDimension - 1, kLargeDimension - 1)
                .value_or(0.0),
            2.0)) {
      fail("The large matrix task result was incorrect.");
      return;
    }
    summary_.set("largeMatrixDimension", kLargeDimension);
    summary_.set("taskCompleted", true);
    if (client.listResources(&list_resources_) == 0) {
      fail("Unable to request resources/list.");
    }
  }

  void handleResources(CppMcpClient::MCPClient &client,
                       const CppMcpClient::ClientEvent &event) {
    // Raw alternative: parse event.data_jsonval and scan result.resources.
    // ResourcesEventHelper returns an owned typed ResourceDefinition.
    const std::optional<CppMcp::ResourceDefinition> resource =
        CppMcpClient::ResourcesEventHelper::findByUri(event, kPortraitUri);
    if (!resource.has_value() ||
        resource->mimeType.value_or(std::string()) != "image/jpeg") {
      fail("The bundled JPEG resource was not advertised.");
      return;
    }
    if (client.readResource(kPortraitUri, &read_portrait_) == 0) {
      fail("Unable to request resources/read.");
    }
  }

  void handlePortrait(const CppMcpClient::ClientEvent &event) {
    const std::vector<std::string> blobs =
        CppMcpClient::ResourcesEventHelper::blobContents(event);
    std::string decoded;
    if (blobs.size() != 1 || !CppMcp::base64Decode(blobs.front(), decoded) ||
        decoded.size() < 4 || static_cast<unsigned char>(decoded[0]) != 0xff ||
        static_cast<unsigned char>(decoded[1]) != 0xd8 ||
        static_cast<unsigned char>(decoded[decoded.size() - 2]) != 0xff ||
        static_cast<unsigned char>(decoded[decoded.size() - 1]) != 0xd9) {
      fail("The bundled JPEG resource was not valid JPEG data.");
      return;
    }
    summary_.set("portraitBytes", decoded.size());
    summary_.set("resourceRead", true);
    summary_.set("success", true);
    finish(0);
  }

  void schedulePoll(const std::string &task_id,
                    std::chrono::milliseconds delay) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (finished_ || poll_stop_) {
      return;
    }
    poll_task_id_ = task_id;
    poll_delay_ = delay;
    poll_requested_ = true;
    condition_.notify_all();
  }

  void pollLoop() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!poll_stop_) {
      condition_.wait(lock, [this]() { return poll_stop_ || poll_requested_; });
      if (poll_stop_) {
        break;
      }
      const std::string task_id = poll_task_id_;
      const std::chrono::milliseconds delay = poll_delay_;
      poll_requested_ = false;
      if (condition_.wait_for(lock, delay, [this]() { return poll_stop_; })) {
        break;
      }
      lock.unlock();
      if (client_.getTask(task_id, &poll_large_) == 0) {
        fail("Unable to poll the large matrix task.");
      }
      lock.lock();
    }
  }

  void fail(const std::string &message) {
    std::cerr << message << '\n';
    finish(1);
  }

  void finish(int exit_code) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (finished_) {
      return;
    }
    exit_code_.store(exit_code);
    finished_ = true;
    condition_.notify_all();
  }

  CppMcpClient::MCPClient client_;
  std::mutex mutex_;
  std::condition_variable condition_;
  bool finished_ = false;
  bool poll_stop_ = false;
  bool poll_requested_ = false;
  std::string poll_task_id_;
  std::chrono::milliseconds poll_delay_{0};
  std::thread poll_thread_;
  std::atomic<int> exit_code_{0};
  Poco::JSON::Object summary_;

  Operation discovery_{Step::Discovery};
  Operation list_tools_{Step::ListTools};
  Operation add_numbers_{Step::AddNumbers};
  Operation multiply_numbers_{Step::MultiplyNumbers};
  Operation multiply_4x4_{Step::Multiply4x4};
  Operation transform_vector_{Step::TransformVector};
  Operation start_large_{Step::StartLargeMultiply};
  Operation poll_large_{Step::PollLargeMultiply};
  Operation list_resources_{Step::ListResources};
  Operation read_portrait_{Step::ReadPortrait};
};

}  // namespace

/**
 * @brief Runs the sample client against a 3D math server.
 *
 * The client verifies discovery, inline math, task-backed large matrix
 * multiplication, and the bundled JPEG Resource.
 */
int main(int argc, char **argv) {
  Math3DClientApplication application(argc, argv);
  return application.run();
}
