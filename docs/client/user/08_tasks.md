# Chapter 08 — Tasks

MRTR pauses one request until the client provides input. A **Task** solves a
different problem: the server accepts long-running work and gives the client a
durable `taskId` to poll, update, or cancel.

Tasks are an MCP extension. Your client must declare support before using the
task methods.

---

## 1. Declare the tasks extension

```cpp
info.capabilities.extensions_jsonObj["io.modelcontextprotocol/tasks"] =
    std::string("{}");
```

Without this capability, `tasks/get`, `tasks/update`, and `tasks/cancel` fail
with `MissingRequiredClientCapability`.

Declaring support means your application understands:

- a Tool call that returns `resultType: "task"`;
- polling with `tasks/get`;
- task status values;
- task input requests;
- task cancellation.

Task work does not emit request-scoped `notifications/progress` or the
deprecated `notifications/message` after the original Tool call has returned
its Task handle. Observe Task state through `tasks/get` or
`notifications/tasks`.

> **Deprecation note:** logging is still valid in MCP 2026-07-28, but new
> implementations should prefer application logging (`stderr` for stdio) and
> OpenTelemetry. Sampling and roots used in Task input are also deprecated;
> elicitation and custom input remain the forward-looking options.

---

## 2. Start task-capable work

Use the normal Tool call:

```cpp
CppMcpClient::RequestHandle start =
    client.callTool("long_operation",
                    R"({"totalMs":5000})");
```

The terminal event for this request can contain:

```json
{
  "result": {
    "resultType": "task",
    "taskId": "task-abc",
    "status": "working",
    "pollIntervalMs": 250
  }
}
```

This terminal event means the **Tool call request** completed by creating a
Task. It does not mean the Task's work completed.

```mermaid
flowchart LR
    ToolCall["tools/call"] --> Created["resultType: task"]
    Created --> Id["Save taskId"]
    Id --> Poll["tasks/get"]
    Poll --> Status{"status"}
    Status -->|working| Poll
    Status -->|input_required| Update["tasks/update"]
    Update --> Poll
    Status -->|completed| Result["Use task result"]
    Status -->|failed / cancelled| End["Handle terminal state"]
```

---

## 3. Save the `taskId`

```cpp
if (event.type ==
        CppMcpClient::ClientEventType::RequestCompleted &&
    event.method == "tools/call") {
  if (CppMcpClient::TasksEventHelper::isTaskCreated(event)) {
    const std::optional<std::string> task_id =
        CppMcpClient::TasksEventHelper::taskId(event);
    // Store task_id in application state.
  }
}
```

`RequestHandle` and `taskId` serve different purposes:

| Identifier | Lifetime | Used for |
| --- | --- | --- |
| `RequestHandle` | One client-side logical request | Correlating callbacks, timeout, cancellation |
| `taskId` | Server-owned Task lifetime | Polling, updating, cancelling server work |

Do not pass a `RequestHandle` to `getTask()`.

---

## 4. Poll the Task

```cpp
CppMcpClient::RequestHandle poll = client.getTask(task_id);
```

Read the returned typed Task object:

```cpp
if (event.type ==
        CppMcpClient::ClientEventType::RequestCompleted &&
    event.method == "tasks/get") {
  const std::optional<CppMcp::Task> task =
      CppMcpClient::TasksEventHelper::task(event);
}
```

Common statuses include:

- `working`;
- `input_required`;
- `completed`;
- `failed`;
- `cancelled`.

Use the server's poll hint when present. Do not create a tight loop that floods
the server.

```cpp
const std::int64_t poll_interval_ms =
    CppMcpClient::TasksEventHelper::pollIntervalMs(event).value_or(500);
```

Schedule the next poll in your application timer rather than sleeping inside
the MCP event callback.

---

## 5. Read a completed result

A completed Task includes its method result:

```cpp
const std::optional<std::string> result_jsonObj =
    CppMcpClient::TasksEventHelper::taskResultJsonObj(event);
if (result_jsonObj.has_value()) {
  std::cout << *result_jsonObj << '\n';
}
```

A failed Task includes an error object:

```cpp
const std::optional<CppMcp::JsonRpcError> error =
    CppMcpClient::TasksEventHelper::taskError(event);
if (error.has_value()) {
  std::cerr << error->code << ": " << error->message << '\n';
}
```

Task failure is different from a failed `tasks/get` request. The poll request
can complete successfully while reporting that the Task itself failed.

---

## 6. Task input is not inline MRTR

A Task can enter `input_required`:

```json
{
  "taskId": "task-abc",
  "status": "input_required",
  "inputRequests": {
    "approval": {
      "method": "elicitation/create",
      "params": {
        "mode": "form",
        "message": "Continue?",
        "requestedSchema": {
          "type": "object",
          "properties": {
            "confirmed": { "type": "boolean" }
          },
          "required": ["confirmed"]
        }
      }
    }
  }
}
```

For inline MRTR, `MCPClient` emits an input event and automatically retries the
original request after `provideInput()`.

For Task input, your application reads `inputRequests` from the Task and sends
`tasks/update`:

```cpp
const auto pending = task.inputRequests.find("approval");
if (pending == task.inputRequests.end() ||
    !std::holds_alternative<CppMcp::ElicitRequest>(
        pending->second.value)) {
  return;
}

CppMcp::ElicitResult accepted;
accepted.action = CppMcp::ElicitationAction::Accept;
accepted.content =
    std::map<std::string, CppMcp::ElicitationValue>();
(*accepted.content)["confirmed"] = true;

std::map<std::string, CppMcp::InputResponse> responses;
responses["approval"] = CppMcp::InputResponse{std::move(accepted)};

CppMcpClient::RequestHandle update = client.updateTask(task_id, responses);
```

```mermaid
flowchart TD
    Inline["Inline MRTR"] --> Provide["provideInput(inputHandle)"]
    Task["Task input_required"] --> Update["updateTask(taskId, inputResponses)"]
```

Task continuation state remains inside the server. Do not expect or echo
`requestState` for Task input.

The server validates responses for standard sampling, elicitation, and roots
requests. If `tasks/update` returns `Invalid params`, keep the task id, inspect
the outstanding `inputRequests` again, and submit a correctly shaped response;
the malformed update does not consume that request.

---

## 7. Partial Task updates

A Task may request several inputs. You can answer them in separate updates:

```cpp
CppMcp::CreateMessageResult sampled;
sampled.role = CppMcp::MessageRole::Assistant;
sampled.contents.push_back(
    CppMcp::SamplingContent::makeText("Sampled answer"));
sampled.model = "application-model";

std::map<std::string, CppMcp::InputResponse> first;
first["sample"] = CppMcp::InputResponse{std::move(sampled)};
client.updateTask(task_id, first);

// The Task may remain input_required with only "roots" outstanding.
CppMcp::ListRootsResult roots;
roots.roots.push_back(
    CppMcp::Root{"file:///workspace", std::string("workspace"), std::nullopt});

std::map<std::string, CppMcp::InputResponse> second;
second["roots"] = CppMcp::InputResponse{std::move(roots)};
client.updateTask(task_id, second);
```

The same `InputRequest` and `InputResponse` variants serve inline and
Task-augmented MRTR. Custom Task requests and responses use their
`CustomInputRequest` and object-string alternatives.

Unknown or already-answered keys do not satisfy outstanding input.

Poll again after an update to observe the current Task state.

---

## 8. Receive Task notifications

Subscribe to selected Task ids:

```cpp
CppMcp::SubscriptionFilter filter;
filter.taskIds.push_back(task_id);

CppMcpClient::RequestHandle subscription =
    client.listen(filter);
```

Updates arrive as `TaskUpdated`:

```cpp
if (event.type == CppMcpClient::ClientEventType::TaskUpdated) {
  const std::optional<CppMcp::Task> task =
      CppMcpClient::NotificationEventHelper::task(event);
}
```

Notifications reduce polling, but applications should still understand
`getTask()` because streams can close and not every deployment uses a
subscription.

---

## 9. Cancel a Task

```cpp
CppMcpClient::RequestHandle cancel =
    client.cancelTask(task_id);
```

This asks the server to cancel the Task. It is not the same as:

```cpp
client.cancel(request_handle);
```

| Call | Cancels |
| --- | --- |
| `cancel(requestHandle)` | One active client-side JSON-RPC request or subscription |
| `cancelTask(taskId)` | Server-owned long-running Task |

After `cancelTask()`, poll until the Task reports `cancelled` if your
application wants to observe what eventually happened. Cancellation is
cooperative and eventually consistent: the Task may remain `working` briefly,
may become `cancelled`, or may finish first with another terminal status.

Cancelling an already-terminal known Task is an idempotent acknowledgement.
An unknown Task id should produce an invalid-params error.

---

## 10. Owner and authorization boundaries

Servers may scope Tasks to an authenticated principal. A Task created by one
principal may be invisible to another.

Your client should:

- retain the credentials used to create the Task;
- avoid exposing Task ids as authorization tokens;
- handle not-found/invalid-params responses without leaking details;
- treat all Task content as server-provided input.

---

## 11. A small Task state machine

```cpp
void handleTask(const CppMcp::Task &task) {
  if (task.status == CppMcp::TaskStatus::Working) {
    // Schedule another getTask().
  } else if (task.status == CppMcp::TaskStatus::InputRequired) {
    // Present task.inputRequests to the application.
  } else if (task.status == CppMcp::TaskStatus::Completed) {
    // Consume task.result_jsonObj.
  } else if (task.status == CppMcp::TaskStatus::Failed) {
    // Report task.error.
  } else if (task.status == CppMcp::TaskStatus::Cancelled) {
    // Mark the operation cancelled.
  }
}
```

Keep Task state in application-owned storage keyed by `taskId`.

---

## Checkpoint

You should now understand:

1. how a Tool call creates a Task;
2. why `RequestHandle` and `taskId` differ;
3. how to poll with `getTask()`;
4. how Task input uses `updateTask()`;
5. how to subscribe to Task updates;
6. how `cancel()` differs from `cancelTask()`.

Next: [Chapter 09 — Lifecycle and Transports](09_lifecycle_and_transports.md).
