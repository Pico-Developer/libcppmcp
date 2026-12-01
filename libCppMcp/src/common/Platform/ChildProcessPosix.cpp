// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/ChildProcess.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>

extern char **environ;

namespace CppMcp {

namespace {

void closeFileDescriptor(int &descriptor) {
  if (descriptor >= 0) {
    ::close(descriptor);
    descriptor = -1;
  }
}

bool moveAboveStandardDescriptors(int &descriptor) {
  if (descriptor > STDERR_FILENO) {
    return true;
  }
  int duplicate = -1;
  do {
    duplicate = ::fcntl(descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
  } while (duplicate < 0 && errno == EINTR);
  if (duplicate < 0) {
    return false;
  }
  closeFileDescriptor(descriptor);
  descriptor = duplicate;
  return true;
}

bool normalizePipeDescriptors(int (&input_pipe)[2], int (&output_pipe)[2],
                              int (&error_pipe)[2]) {
  return moveAboveStandardDescriptors(input_pipe[0]) &&
         moveAboveStandardDescriptors(input_pipe[1]) &&
         moveAboveStandardDescriptors(output_pipe[0]) &&
         moveAboveStandardDescriptors(output_pipe[1]) &&
         moveAboveStandardDescriptors(error_pipe[0]) &&
         moveAboveStandardDescriptors(error_pipe[1]);
}

bool writeAll(int descriptor, const char *data, std::size_t size) {
  sigset_t signal_set;
  sigset_t previous_set;
  sigemptyset(&signal_set);
  sigaddset(&signal_set, SIGPIPE);
  const bool mask_changed =
      ::pthread_sigmask(SIG_BLOCK, &signal_set, &previous_set) == 0;

  bool success = true;
  int write_error = 0;
  std::size_t offset = 0;
  while (offset < size) {
    const ssize_t count = ::write(descriptor, data + offset, size - offset);
    if (count > 0) {
      offset += static_cast<std::size_t>(count);
      continue;
    }
    if (count == -1 && errno == EINTR) {
      continue;
    }
    success = false;
    write_error = errno;
    break;
  }

  if (mask_changed) {
    if (!success && write_error == EPIPE &&
        sigismember(&previous_set, SIGPIPE) == 0) {
      int received_signal = 0;
      (void)::sigwait(&signal_set, &received_signal);
    }
    (void)::pthread_sigmask(SIG_SETMASK, &previous_set, nullptr);
  }
  return success;
}

bool waitForChild(pid_t process_id, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  for (;;) {
    int status = 0;
    const pid_t result = ::waitpid(process_id, &status, WNOHANG);
    if (result == process_id || (result < 0 && errno == ECHILD)) {
      return true;
    }
    if (result < 0 && errno != EINTR) {
      return false;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

std::ptrdiff_t readDescriptor(int descriptor, char *data,
                              std::size_t capacity) {
  if (descriptor < 0 || data == nullptr || capacity == 0) {
    return -1;
  }
  for (;;) {
    const ssize_t count = ::read(descriptor, data, capacity);
    if (count < 0 && errno == EINTR) {
      continue;
    }
    return static_cast<std::ptrdiff_t>(count);
  }
}

class PosixChildProcess final : public ChildProcess {
 public:
  ~PosixChildProcess() override { stop(); }

  bool start(const std::vector<std::string> &command) override {
    if (command.empty() || process_id_ > 0) {
      return false;
    }

    int input_pipe[2] = {-1, -1};
    int output_pipe[2] = {-1, -1};
    int error_pipe[2] = {-1, -1};
    if (::pipe(input_pipe) != 0) {
      return false;
    }
    if (::pipe(output_pipe) != 0) {
      closeFileDescriptor(input_pipe[0]);
      closeFileDescriptor(input_pipe[1]);
      return false;
    }
    if (::pipe(error_pipe) != 0) {
      closeFileDescriptor(input_pipe[0]);
      closeFileDescriptor(input_pipe[1]);
      closeFileDescriptor(output_pipe[0]);
      closeFileDescriptor(output_pipe[1]);
      return false;
    }
    if (!normalizePipeDescriptors(input_pipe, output_pipe, error_pipe)) {
      closeFileDescriptor(input_pipe[0]);
      closeFileDescriptor(input_pipe[1]);
      closeFileDescriptor(output_pipe[0]);
      closeFileDescriptor(output_pipe[1]);
      closeFileDescriptor(error_pipe[0]);
      closeFileDescriptor(error_pipe[1]);
      return false;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, input_pipe[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, output_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, error_pipe[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, input_pipe[1]);
    posix_spawn_file_actions_addclose(&actions, output_pipe[0]);
    posix_spawn_file_actions_addclose(&actions, error_pipe[0]);
    posix_spawn_file_actions_addclose(&actions, input_pipe[0]);
    posix_spawn_file_actions_addclose(&actions, output_pipe[1]);
    posix_spawn_file_actions_addclose(&actions, error_pipe[1]);

    std::vector<char *> arguments;
    arguments.reserve(command.size() + 1);
    for (const std::string &value : command) {
      arguments.push_back(const_cast<char *>(value.c_str()));
    }
    arguments.push_back(nullptr);

    pid_t child_process_id = -1;
    const int result = ::posix_spawnp(&child_process_id, arguments[0], &actions,
                                      nullptr, arguments.data(), environ);
    posix_spawn_file_actions_destroy(&actions);

    closeFileDescriptor(input_pipe[0]);
    closeFileDescriptor(output_pipe[1]);
    closeFileDescriptor(error_pipe[1]);
    if (result != 0) {
      closeFileDescriptor(input_pipe[1]);
      closeFileDescriptor(output_pipe[0]);
      closeFileDescriptor(error_pipe[0]);
      return false;
    }

    process_id_ = child_process_id;
    input_descriptor_ = input_pipe[1];
    output_descriptor_ = output_pipe[0];
    error_descriptor_ = error_pipe[0];
    return true;
  }

  bool writeStdin(const char *data, std::size_t size) override {
    if (input_descriptor_ < 0) {
      return false;
    }
    if (!writeAll(input_descriptor_, data, size)) {
      closeFileDescriptor(input_descriptor_);
      return false;
    }
    return true;
  }

  std::ptrdiff_t readStdout(char *data, std::size_t capacity) override {
    const std::ptrdiff_t count =
        readDescriptor(output_descriptor_, data, capacity);
    if (count <= 0) {
      closeFileDescriptor(output_descriptor_);
    }
    return count;
  }

  std::ptrdiff_t readStderr(char *data, std::size_t capacity) override {
    const std::ptrdiff_t count =
        readDescriptor(error_descriptor_, data, capacity);
    if (count <= 0) {
      closeFileDescriptor(error_descriptor_);
    }
    return count;
  }

  void stop() override {
    closeFileDescriptor(input_descriptor_);
    const pid_t process_id = std::exchange(process_id_, -1);
    if (process_id > 0) {
      (void)::kill(process_id, SIGTERM);
      if (!waitForChild(process_id, std::chrono::seconds(2))) {
        (void)::kill(process_id, SIGKILL);
        while (::waitpid(process_id, nullptr, 0) < 0 && errno == EINTR) {
        }
      }
    }
  }

 private:
  pid_t process_id_ = -1;
  int input_descriptor_ = -1;
  int output_descriptor_ = -1;
  int error_descriptor_ = -1;
};

}  // namespace

std::unique_ptr<ChildProcess> createChildProcess() {
  return std::make_unique<PosixChildProcess>();
}

}  // namespace CppMcp
