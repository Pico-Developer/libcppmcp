// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "BashShell.h"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace McpShellServerExample {

// Local helpers
// ============================================================================

/**
 * @brief Write the full buffer to a file descriptor.
 * @return True on success, false on error.
 */
static bool writeAll(int fd, const char *data, size_t len) {
  size_t off = 0;
  while (off < len) {
    const ssize_t n = ::write(fd, data + off, len - off);
    if (n > 0) {
      off += static_cast<size_t>(n);
      continue;
    }
    if (n == -1 && errno == EINTR) {
      continue;
    }
    return false;
  }
  return true;
}

/**
 * @brief Log a message to stderr.
 */
static void logEvent(const std::string &message) {
  std::cerr << message << '\n';
}

static std::atomic<std::uint64_t> g_marker_id{1};

// BashShell
// ============================================================================

BashShell::BashShell(const std::string &id)
    : shell_id_(id), pid_(-1), input_fd_(-1), output_fd_(-1) {}

BashShell::~BashShell() { closeShell(); }

// BashShell::start
// ---------------------------------------------------------------------------

bool BashShell::start() {
  ::signal(SIGPIPE, SIG_IGN);
  logEvent("Creating bash shell: " + shell_id_);

  // Two anonymous pipes wire the parent to the child's stdio: stdin_pipe
  // carries commands the parent writes to bash; stdout_pipe carries bash's
  // combined stdout+stderr back to the parent.
  int stdin_pipe[2] = {-1, -1};
  int stdout_pipe[2] = {-1, -1};
  if (pipe(stdin_pipe) == -1) {
    logEvent("Failed to create stdin pipe for shell: " + shell_id_);
    return false;
  }
  if (pipe(stdout_pipe) == -1) {
    logEvent("Failed to create pipes for shell: " + shell_id_);
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    return false;
  }

  pid_ = fork();
  if (pid_ == -1) {
    logEvent("Failed to fork process for shell: " + shell_id_);
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stdout_pipe[1]);
    return false;
  }

  if (pid_ == 0) {
    // Child: close the parent-side ends, then redirect the child's std fds onto
    // the pipes.
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);

    // dup2 makes STDIN read from stdin_pipe and STDOUT/STDERR both write to
    // stdout_pipe, so the parent sees a single merged output stream.
    if (dup2(stdin_pipe[0], STDIN_FILENO) == -1 ||
        dup2(stdout_pipe[1], STDOUT_FILENO) == -1 ||
        dup2(stdout_pipe[1], STDERR_FILENO) == -1) {
      _exit(EXIT_FAILURE);
    }

    // Original descriptors are now duplicated onto the std fds; drop the
    // extras.
    close(stdin_pipe[0]);
    close(stdout_pipe[1]);

    // Replace the child image with bash. --noprofile/--norc keep the
    // environment deterministic. execlp only returns on failure, so reaching
    // _exit means exec failed.
    execlp("bash", "bash", "--noprofile", "--norc", nullptr);
    _exit(EXIT_FAILURE);
  }

  // Parent: close the child-side ends and keep the write end of stdin / read
  // end of stdout.
  close(stdin_pipe[0]);
  close(stdout_pipe[1]);

  input_fd_ = stdin_pipe[1];
  output_fd_ = stdout_pipe[0];

  // Make reads on the output pipe non-blocking so readOutput() can drain
  // whatever is available and return immediately instead of stalling when the
  // command is still running.
  const int flags = fcntl(output_fd_, F_GETFL, 0);
  fcntl(output_fd_, F_SETFL, flags | O_NONBLOCK);

  logEvent("Successfully created bash shell: " + shell_id_ +
           " (PID: " + std::to_string(pid_) + ")");
  return true;
}

// BashShell::executeCommand
// ---------------------------------------------------------------------------

std::string BashShell::executeCommand(
    const std::string &command,
    const std::function<void(const std::string &)> &onOutput) {
  std::lock_guard<std::mutex> lock(command_mutex_);

  if (input_fd_ == -1) {
    logEvent("Cannot execute command - shell not initialized: " + shell_id_);
    return "Error: Shell not initialized";
  }

  logEvent("Executing command in shell " + shell_id_ + ": " + command);

  // Append a per-execution sentinel marker so we can detect when the command
  // has finished. This avoids collisions with command output.
  const std::uint64_t marker_id = g_marker_id.fetch_add(1);
  const std::string marker = "__COMMAND_DONE_MARKER_" +
                             std::to_string(static_cast<std::int64_t>(pid_)) +
                             "_" + std::to_string(marker_id) + "__";
  std::string full_command = command + "\nprintf '%s' '" + marker + "'\n";

  if (!writeAll(input_fd_, full_command.c_str(), full_command.length())) {
    logEvent("Failed to write command to shell stdin: " + shell_id_);
    return "Error: Failed to write command to shell";
  }

  std::string full_output;
  std::string buffer;
  size_t marker_len = marker.length();

  while (true) {
    std::string chunk = readOutput();
    if (!chunk.empty()) {
      buffer += chunk;

      size_t pos = buffer.find(marker);
      if (pos != std::string::npos) {
        // Marker reached: everything before it is the real command output; stop
        // reading.
        std::string final_part = buffer.substr(0, pos);
        if (!final_part.empty()) {
          if (onOutput) {
            onOutput(final_part);
          }
          full_output += final_part;
        }
        break;
      } else {
        // The marker may be split across reads, so retain the last marker_len
        // bytes in the buffer; only stream/keep the part that cannot be a
        // partial marker prefix.
        if (buffer.length() > marker_len) {
          size_t streamable_len = buffer.length() - marker_len;
          std::string to_stream = buffer.substr(0, streamable_len);
          if (onOutput) {
            onOutput(to_stream);
          }
          full_output += to_stream;
          buffer = buffer.substr(streamable_len);
        }
      }
    } else {
      // No data right now. Reap the child non-blockingly; if it exited (or is
      // already gone) flush whatever remains and stop, otherwise back off
      // briefly before polling again.
      int status;
      pid_t p = waitpid(pid_, &status, WNOHANG);
      if (p == pid_ || (p == -1 && errno == ECHILD)) {
        if (!buffer.empty()) {
          if (onOutput) {
            onOutput(buffer);
          }
          full_output += buffer;
        }
        if (input_fd_ != -1) {
          close(input_fd_);
          input_fd_ = -1;
        }
        if (output_fd_ != -1) {
          close(output_fd_);
          output_fd_ = -1;
        }
        pid_ = -1;
        break;
      }
      usleep(50000);
    }
  }

  logEvent("Command output from shell " + shell_id_ + ": " +
           std::to_string(full_output.length()) + " characters");
  return full_output;
}

// BashShell::readOutput
// ---------------------------------------------------------------------------

std::string BashShell::readOutput() {
  if (output_fd_ == -1) {
    return "";
  }

  char buffer[4096];
  std::string output;
  ssize_t bytes_read;

  // Read available bytes in non-blocking mode. output_fd_ is configured with
  // O_NONBLOCK; command_mutex_ serializes access to the shell.
  // NOLINTNEXTLINE(clang-analyzer-unix.BlockInCriticalSection)
  while ((bytes_read = read(output_fd_, buffer, sizeof(buffer) - 1)) > 0) {
    buffer[bytes_read] = '\0';
    output += buffer;
  }

  return output;
}

// BashShell::closeShell
// ---------------------------------------------------------------------------

void BashShell::closeShell() {
  std::lock_guard<std::mutex> lock(command_mutex_);

  logEvent("Closing bash shell: " + shell_id_);

  if (input_fd_ != -1) {
    close(input_fd_);
    input_fd_ = -1;
  }

  if (output_fd_ != -1) {
    close(output_fd_);
    output_fd_ = -1;
  }

  if (pid_ > 0) {
    // Closing input_fd_ above sends EOF to bash, which normally exits on its
    // own; SIGTERM is a belt-and-suspenders nudge, and the blocking waitpid
    // reaps the child to avoid a zombie.
    logEvent("Terminating shell process: " + shell_id_ +
             " (PID: " + std::to_string(pid_) + ")");
    kill(pid_, SIGTERM);
    waitpid(pid_, nullptr, 0);
    pid_ = -1;
  }

  logEvent("Shell closed: " + shell_id_);
}

// BashShell accessors
// ---------------------------------------------------------------------------

const std::string &BashShell::getId() const { return shell_id_; }

bool BashShell::isActive() const {
  std::lock_guard<std::mutex> lock(command_mutex_);
  return pid_ > 0;
}

pid_t BashShell::getPid() const {
  std::lock_guard<std::mutex> lock(command_mutex_);
  return pid_;
}

}  // namespace McpShellServerExample
