// Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
// SPDX-License-Identifier: Apache-2.0
#include "private/common/Platform/ChildProcess.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

namespace CppMcp {

namespace {

void closeHandle(HANDLE &handle) {
  if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle);
    handle = nullptr;
  }
}

class AttributeList {
 public:
  bool initialize() {
    SIZE_T bytes = 0;
    (void)::InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (bytes == 0) {
      return false;
    }
    storage_ = std::make_unique<unsigned char[]>(bytes);
    list_ = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage_.get());
    if (::InitializeProcThreadAttributeList(list_, 1, 0, &bytes) == FALSE) {
      list_ = nullptr;
      storage_.reset();
      return false;
    }
    return true;
  }

  bool setInheritedHandles(HANDLE *handles, std::size_t count) {
    if (list_ == nullptr || handles == nullptr ||
        count > std::numeric_limits<SIZE_T>::max() / sizeof(HANDLE)) {
      return false;
    }
    return ::UpdateProcThreadAttribute(
               list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
               static_cast<SIZE_T>(count * sizeof(HANDLE)), nullptr,
               nullptr) != FALSE;
  }

  PPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

  ~AttributeList() {
    if (list_ != nullptr) {
      ::DeleteProcThreadAttributeList(list_);
    }
  }

 private:
  std::unique_ptr<unsigned char[]> storage_;
  PPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

std::wstring utf8ToWide(const std::string &value) {
  if (value.empty() || value.size() > static_cast<std::size_t>(
                                          std::numeric_limits<int>::max())) {
    return std::wstring();
  }
  const int required =
      ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), nullptr, 0);
  if (required <= 0) {
    return std::wstring();
  }
  std::wstring wide(static_cast<std::size_t>(required), L'\0');
  const int converted = ::MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
      static_cast<int>(value.size()), wide.data(), required);
  return converted == required ? wide : std::wstring();
}

std::wstring quoteArgument(const std::wstring &argument) {
  if (!argument.empty() &&
      argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    return argument;
  }

  std::wstring quoted(1, L'"');
  std::size_t backslashes = 0;
  for (wchar_t character : argument) {
    if (character == L'\\') {
      ++backslashes;
      continue;
    }
    if (character == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted.push_back(L'"');
      backslashes = 0;
      continue;
    }
    quoted.append(backslashes, L'\\');
    backslashes = 0;
    quoted.push_back(character);
  }
  quoted.append(backslashes * 2, L'\\');
  quoted.push_back(L'"');
  return quoted;
}

std::wstring makeCommandLine(const std::vector<std::string> &command) {
  std::wstring command_line;
  for (const std::string &argument : command) {
    const std::wstring wide = utf8ToWide(argument);
    if (!argument.empty() && wide.empty()) {
      return std::wstring();
    }
    if (!command_line.empty()) {
      command_line.push_back(L' ');
    }
    command_line += quoteArgument(wide);
  }
  return command_line;
}

std::ptrdiff_t readHandle(HANDLE handle, char *data, std::size_t capacity) {
  if (handle == nullptr || data == nullptr || capacity == 0) {
    return -1;
  }
  const DWORD requested = static_cast<DWORD>(
      std::min<std::size_t>(capacity, static_cast<std::size_t>(MAXDWORD)));
  DWORD read_count = 0;
  if (::ReadFile(handle, data, requested, &read_count, nullptr) != FALSE) {
    return static_cast<std::ptrdiff_t>(read_count);
  }
  const DWORD error = ::GetLastError();
  return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF ? 0 : -1;
}

class WindowsChildProcess final : public ChildProcess {
 public:
  ~WindowsChildProcess() override {
    stop();
    closeHandle(output_read_);
    closeHandle(error_read_);
  }

  bool start(const std::vector<std::string> &command) override {
    if (command.empty() || process_ != nullptr) {
      return false;
    }

    closeHandle(output_read_);
    closeHandle(error_read_);

    SECURITY_ATTRIBUTES security_attributes{};
    security_attributes.nLength = sizeof(security_attributes);
    security_attributes.bInheritHandle = TRUE;

    HANDLE input_read = nullptr;
    HANDLE output_write = nullptr;
    HANDLE error_write = nullptr;
    if (::CreatePipe(&input_read, &input_write_, &security_attributes, 0) ==
            FALSE ||
        ::SetHandleInformation(input_write_, HANDLE_FLAG_INHERIT, 0) == FALSE ||
        ::CreatePipe(&output_read_, &output_write, &security_attributes, 0) ==
            FALSE ||
        ::SetHandleInformation(output_read_, HANDLE_FLAG_INHERIT, 0) == FALSE ||
        ::CreatePipe(&error_read_, &error_write, &security_attributes, 0) ==
            FALSE ||
        ::SetHandleInformation(error_read_, HANDLE_FLAG_INHERIT, 0) == FALSE) {
      closeHandle(input_read);
      closeHandle(input_write_);
      closeHandle(output_read_);
      closeHandle(output_write);
      closeHandle(error_read_);
      closeHandle(error_write);
      return false;
    }

    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(startup_info);
    startup_info.dwFlags = STARTF_USESTDHANDLES;
    startup_info.hStdInput = input_read;
    startup_info.hStdOutput = output_write;
    startup_info.hStdError = error_write;

    HANDLE inherited_handles[] = {input_read, output_write, error_write};
    AttributeList attributes;
    if (!attributes.initialize() ||
        !attributes.setInheritedHandles(inherited_handles,
                                        std::size(inherited_handles))) {
      closeHandle(input_read);
      closeHandle(input_write_);
      closeHandle(output_read_);
      closeHandle(output_write);
      closeHandle(error_read_);
      closeHandle(error_write);
      return false;
    }

    STARTUPINFOEXW extended_startup{};
    extended_startup.StartupInfo = startup_info;
    extended_startup.StartupInfo.cb = sizeof(extended_startup);
    extended_startup.lpAttributeList = attributes.get();

    PROCESS_INFORMATION process_info{};
    std::wstring command_line = makeCommandLine(command);
    if (command_line.empty()) {
      closeHandle(input_read);
      closeHandle(input_write_);
      closeHandle(output_read_);
      closeHandle(output_write);
      closeHandle(error_read_);
      closeHandle(error_write);
      return false;
    }
    std::vector<wchar_t> mutable_command(command_line.begin(),
                                         command_line.end());
    mutable_command.push_back(L'\0');

    const BOOL created = ::CreateProcessW(
        nullptr, mutable_command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
        &extended_startup.StartupInfo, &process_info);
    closeHandle(input_read);
    closeHandle(output_write);
    closeHandle(error_write);
    if (created == FALSE) {
      closeHandle(input_write_);
      closeHandle(output_read_);
      closeHandle(error_read_);
      return false;
    }

    process_ = process_info.hProcess;
    closeHandle(process_info.hThread);
    return true;
  }

  bool writeStdin(const char *data, std::size_t size) override {
    if (input_write_ == nullptr || data == nullptr) {
      return false;
    }
    std::size_t offset = 0;
    while (offset < size) {
      const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
          size - offset, static_cast<std::size_t>(MAXDWORD)));
      DWORD written = 0;
      if (::WriteFile(input_write_, data + offset, requested, &written,
                      nullptr) == FALSE ||
          written == 0) {
        closeHandle(input_write_);
        return false;
      }
      offset += static_cast<std::size_t>(written);
    }
    return true;
  }

  std::ptrdiff_t readStdout(char *data, std::size_t capacity) override {
    const std::ptrdiff_t count = readHandle(output_read_, data, capacity);
    if (count <= 0) {
      closeHandle(output_read_);
    }
    return count;
  }

  std::ptrdiff_t readStderr(char *data, std::size_t capacity) override {
    const std::ptrdiff_t count = readHandle(error_read_, data, capacity);
    if (count <= 0) {
      closeHandle(error_read_);
    }
    return count;
  }

  void stop() override {
    closeHandle(input_write_);
    HANDLE process = std::exchange(process_, nullptr);
    if (process == nullptr) {
      return;
    }
    DWORD wait_result = ::WaitForSingleObject(process, 2000);
    if (wait_result == WAIT_TIMEOUT) {
      (void)::TerminateProcess(process, 1);
      wait_result = ::WaitForSingleObject(process, 2000);
    }
    if (wait_result != WAIT_OBJECT_0) {
      (void)::TerminateProcess(process, 1);
      (void)::WaitForSingleObject(process, 2000);
    }
    ::CloseHandle(process);
  }

 private:
  HANDLE process_ = nullptr;
  HANDLE input_write_ = nullptr;
  HANDLE output_read_ = nullptr;
  HANDLE error_read_ = nullptr;
};

}  // namespace

std::unique_ptr<ChildProcess> createChildProcess() {
  return std::make_unique<WindowsChildProcess>();
}

}  // namespace CppMcp
