#include "platform/process.h"

#include "platform/process_text.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ft::platform {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kPollSliceMs = 20;
constexpr DWORD kTerminateExitCode = 137;
constexpr std::size_t kReadBudgetBytes = 256 * 1024;

class OwnedHandle {
 public:
  OwnedHandle() = default;
  explicit OwnedHandle(HANDLE handle) : value_(handle) {}
  OwnedHandle(const OwnedHandle&) = delete;
  OwnedHandle& operator=(const OwnedHandle&) = delete;

  OwnedHandle(OwnedHandle&& other) noexcept : value_(other.value_) { other.value_ = nullptr; }

  OwnedHandle& operator=(OwnedHandle&& other) noexcept {
    if (this != &other) {
      reset(other.value_);
      other.value_ = nullptr;
    }
    return *this;
  }

  ~OwnedHandle() { reset(); }

  [[nodiscard]] HANDLE get() const { return value_; }
  [[nodiscard]] bool valid() const { return value_ != nullptr && value_ != INVALID_HANDLE_VALUE; }

  void reset(HANDLE handle = nullptr) {
    if (valid()) {
      CloseHandle(value_);
    }
    value_ = handle;
  }

 private:
  HANDLE value_ = nullptr;
};

struct Pipe {
  OwnedHandle read;
  OwnedHandle write;
};

std::string describe_windows_error(std::string_view action, DWORD code);

// Restricts inheritance to the child's three standard handles. Without an
// explicit handle list, concurrently spawning adb and fastboot lets one child
// inherit the other's pipe write ends, keeping the pipe open after the tool
// exits (adb's long-lived server makes this hang the caller).
class ProcessAttributeList {
 public:
  ProcessAttributeList() = default;
  ProcessAttributeList(const ProcessAttributeList&) = delete;
  ProcessAttributeList& operator=(const ProcessAttributeList&) = delete;

  ~ProcessAttributeList() {
    if (list_ != nullptr) {
      DeleteProcThreadAttributeList(list_);
    }
  }

  bool initialize(std::vector<HANDLE>& handles, std::string& detail) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (size == 0) {
      detail = describe_windows_error("InitializeProcThreadAttributeList", GetLastError());
      return false;
    }
    storage_.resize(size);
    list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
    if (!InitializeProcThreadAttributeList(list_, 1, 0, &size)) {
      detail = describe_windows_error("InitializeProcThreadAttributeList", GetLastError());
      list_ = nullptr;
      return false;
    }
    if (!UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   handles.data(), handles.size() * sizeof(HANDLE), nullptr,
                                   nullptr)) {
      detail = describe_windows_error("UpdateProcThreadAttribute", GetLastError());
      DeleteProcThreadAttributeList(list_);
      list_ = nullptr;
      return false;
    }
    return true;
  }

  [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

 private:
  std::vector<unsigned char> storage_;
  LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

bool utf8_to_wide(std::string_view text, std::wstring& out) {
  if (text.empty()) {
    out.clear();
    return true;
  }
  if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return false;
  }
  const int input_size = static_cast<int>(text.size());
  const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size,
                                         nullptr, 0);
  if (needed <= 0) {
    return false;
  }
  out.resize(static_cast<std::size_t>(needed));
  const int written =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size, out.data(), needed);
  if (written <= 0) {
    return false;
  }
  out.resize(static_cast<std::size_t>(written));
  return true;
}

std::string wide_to_utf8(const wchar_t* text, int length) {
  if (length <= 0) {
    return {};
  }
  const int needed =
      WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed), '\0');
  const int written =
      WideCharToMultiByte(CP_UTF8, 0, text, length, out.data(), needed, nullptr, nullptr);
  if (written <= 0) {
    return {};
  }
  out.resize(static_cast<std::size_t>(written));
  return out;
}

std::string system_error_message(DWORD code) {
  LPWSTR buffer = nullptr;
  const DWORD length = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
      reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
  std::string message;
  if (length > 0 && buffer != nullptr) {
    message = wide_to_utf8(buffer, static_cast<int>(length));
    LocalFree(buffer);
  }
  while (!message.empty() &&
         (message.back() == '\r' || message.back() == '\n' || message.back() == ' ')) {
    message.pop_back();
  }
  if (message.empty()) {
    return "Windows error " + std::to_string(code);
  }
  return message + " (error " + std::to_string(code) + ")";
}

std::string path_environment() {
  const DWORD needed = GetEnvironmentVariableW(L"PATH", nullptr, 0);
  if (needed == 0) {
    return "<unset>";
  }
  std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
  const DWORD written = GetEnvironmentVariableW(L"PATH", buffer.data(), needed);
  if (written == 0 || written >= needed) {
    return "<unavailable>";
  }
  return wide_to_utf8(buffer.data(), static_cast<int>(written));
}

std::string describe_windows_error(std::string_view action, DWORD code) {
  return std::string(action) + " failed: " + system_error_message(code);
}

ProcessResult fail(ProcessError error, std::string detail) {
  ProcessResult result;
  result.error = error;
  result.detail = std::move(detail);
  return result;
}

// Implements the quoting rules used by CommandLineToArgvW so that argv round
// trips through CreateProcessW unchanged.
void append_quoted_argument(std::wstring& command_line, const std::wstring& argument) {
  if (!command_line.empty()) {
    command_line.push_back(L' ');
  }
  if (argument.empty()) {
    command_line += L"\"\"";
    return;
  }

  const bool needs_quotes =
      argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
  if (!needs_quotes) {
    command_line += argument;
    return;
  }

  command_line.push_back(L'"');
  std::size_t backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    if (c == L'"') {
      command_line.append(backslashes * 2 + 1, L'\\');
      command_line.push_back(L'"');
      backslashes = 0;
      continue;
    }
    command_line.append(backslashes, L'\\');
    backslashes = 0;
    command_line.push_back(c);
  }
  command_line.append(backslashes * 2, L'\\');
  command_line.push_back(L'"');
}

bool build_command_line(const std::vector<std::string>& argv, std::wstring& command_line,
                        std::string& detail) {
  for (std::size_t i = 0; i < argv.size(); ++i) {
    if (argv[i].find('\0') != std::string::npos) {
      detail = "argument " + std::to_string(i) + " contains a NUL byte";
      return false;
    }
    std::wstring wide;
    if (!utf8_to_wide(argv[i], wide)) {
      detail = "argument " + std::to_string(i) + " is not valid UTF-8";
      return false;
    }
    append_quoted_argument(command_line, wide);
  }
  return true;
}

bool create_pipe(Pipe& pipe, std::string& detail) {
  HANDLE read = nullptr;
  HANDLE write = nullptr;
  SECURITY_ATTRIBUTES attributes{};
  attributes.nLength = sizeof(attributes);
  attributes.bInheritHandle = TRUE;
  if (!CreatePipe(&read, &write, &attributes, 0)) {
    detail = describe_windows_error("CreatePipe", GetLastError());
    return false;
  }
  pipe.read.reset(read);
  pipe.write.reset(write);
  if (!SetHandleInformation(pipe.read.get(), HANDLE_FLAG_INHERIT, 0)) {
    detail = describe_windows_error("SetHandleInformation", GetLastError());
    return false;
  }
  return true;
}

bool open_nul_stdin(OwnedHandle& handle, std::string& detail) {
  SECURITY_ATTRIBUTES attributes{};
  attributes.nLength = sizeof(attributes);
  attributes.bInheritHandle = TRUE;
  const HANDLE stdin_handle =
      CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (stdin_handle == INVALID_HANDLE_VALUE) {
    detail = describe_windows_error("CreateFile(NUL)", GetLastError());
    return false;
  }
  handle.reset(stdin_handle);
  return true;
}

bool is_pipe_eof_error(DWORD code) {
  return code == ERROR_BROKEN_PIPE || code == ERROR_PIPE_NOT_CONNECTED || code == ERROR_NO_DATA;
}

void terminate_process_tree(HANDLE process, HANDLE job) {
  if (process == nullptr || process == INVALID_HANDLE_VALUE) {
    return;
  }
  bool terminated = false;
  if (job != nullptr && job != INVALID_HANDLE_VALUE) {
    terminated = TerminateJobObject(job, kTerminateExitCode) != FALSE;
  }
  if (!terminated) {
    terminated = TerminateProcess(process, kTerminateExitCode) != FALSE;
  }
  if (WaitForSingleObject(process, 5000) != WAIT_OBJECT_0 && terminated) {
    TerminateProcess(process, kTerminateExitCode);
    WaitForSingleObject(process, 5000);
  }
}

struct ReadSink {
  HANDLE handle = nullptr;
  std::string* capture = nullptr;
  LineCallback* line_cb = nullptr;
  std::unique_ptr<detail::LineSplitter> splitter;
  bool eof = false;
};

void mark_eof(ReadSink& sink) {
  if (sink.eof) {
    return;
  }
  sink.eof = true;
  if (sink.splitter) {
    sink.splitter->flush();
  }
}

// Reads only bytes PeekNamedPipe reports as available, so the polling loop stays
// responsive to timeout and cancellation.
bool pump(ReadSink& sink, bool limited, std::size_t& total_captured, std::size_t max_capture,
          bool& truncated) {
  if (sink.eof || sink.handle == nullptr) {
    return true;
  }

  char buffer[65536];
  std::size_t budget = kReadBudgetBytes;
  while (budget > 0) {
    DWORD available = 0;
    if (!PeekNamedPipe(sink.handle, nullptr, 0, nullptr, &available, nullptr)) {
      const DWORD code = GetLastError();
      if (is_pipe_eof_error(code)) {
        mark_eof(sink);
        return true;
      }
      return false;
    }
    if (available == 0) {
      return true;
    }

    const DWORD chunk = static_cast<DWORD>(sizeof(buffer));
    const DWORD to_read = std::min(available, chunk);
    DWORD read = 0;
    if (!ReadFile(sink.handle, buffer, to_read, &read, nullptr)) {
      const DWORD code = GetLastError();
      if (is_pipe_eof_error(code)) {
        mark_eof(sink);
        return true;
      }
      return false;
    }
    if (read == 0) {
      mark_eof(sink);
      return true;
    }

    const std::size_t count = static_cast<std::size_t>(read);
    budget = count >= budget ? 0 : budget - count;
    if (sink.splitter) {
      sink.splitter->feed(buffer, count);
    }
    if (sink.capture != nullptr && limited) {
      const std::size_t room =
          max_capture > total_captured ? max_capture - total_captured : 0;
      if (count <= room) {
        sink.capture->append(buffer, count);
        total_captured += count;
      } else {
        if (room > 0) {
          sink.capture->append(buffer, room);
          total_captured += room;
        }
        truncated = true;
      }
    }
  }
  return true;
}

ProcessResult run_impl(const std::vector<std::string>& argv, const ProcessOptions& opts,
                       const LineCallback* on_stdout, const LineCallback* on_stderr) {
  if (argv.empty()) {
    return fail(ProcessError::EmptyArgv, "argv is empty");
  }
  if (opts.cancel != nullptr && opts.cancel->cancelled.load()) {
    return fail(ProcessError::Cancelled, "cancelled");
  }

  std::wstring command_line;
  std::string build_detail;
  if (!build_command_line(argv, command_line, build_detail)) {
    return fail(ProcessError::SpawnFailed, std::move(build_detail));
  }

  const bool merged = opts.merge_stderr;
  Pipe out_pipe;
  Pipe err_pipe;
  std::string io_detail;
  if (!create_pipe(out_pipe, io_detail)) {
    return fail(ProcessError::IoError, std::move(io_detail));
  }
  if (!merged && !create_pipe(err_pipe, io_detail)) {
    return fail(ProcessError::IoError, std::move(io_detail));
  }

  OwnedHandle stdin_handle;
  if (!open_nul_stdin(stdin_handle, io_detail)) {
    return fail(ProcessError::IoError, std::move(io_detail));
  }

  OwnedHandle job;
  const HANDLE raw_job = CreateJobObjectW(nullptr, nullptr);
  if (raw_job != nullptr) {
    job.reset(raw_job);
  }

  std::vector<HANDLE> inherited_handles;
  inherited_handles.push_back(stdin_handle.get());
  inherited_handles.push_back(out_pipe.write.get());
  if (!merged) {
    inherited_handles.push_back(err_pipe.write.get());
  }
  ProcessAttributeList attribute_list;
  if (!attribute_list.initialize(inherited_handles, io_detail)) {
    return fail(ProcessError::SpawnFailed, std::move(io_detail));
  }

  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.StartupInfo.wShowWindow = SW_HIDE;
  startup.StartupInfo.hStdInput = stdin_handle.get();
  startup.StartupInfo.hStdOutput = out_pipe.write.get();
  startup.StartupInfo.hStdError = merged ? out_pipe.write.get() : err_pipe.write.get();
  startup.lpAttributeList = attribute_list.get();

  PROCESS_INFORMATION process_info{};
  const DWORD creation_flags =
      CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
  if (!CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, TRUE, creation_flags,
                      nullptr, nullptr, reinterpret_cast<LPSTARTUPINFOW>(&startup),
                      &process_info)) {
    const DWORD code = GetLastError();
    std::string detail =
        "failed to spawn '" + argv[0] + "': " + system_error_message(code);
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
      detail += "; PATH=" + path_environment();
      return fail(ProcessError::ToolNotFound, std::move(detail));
    }
    return fail(ProcessError::SpawnFailed, std::move(detail));
  }

  OwnedHandle process(process_info.hProcess);
  OwnedHandle thread(process_info.hThread);
  if (job.valid() && !AssignProcessToJobObject(job.get(), process.get())) {
    // Older Windows versions may reject nested jobs. Keep running without a
    // job so timeout handling falls back to TerminateProcess on the root.
    job.reset();
  }

  if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
    const DWORD code = GetLastError();
    terminate_process_tree(process.get(), job.get());
    return fail(ProcessError::SpawnFailed, describe_windows_error("ResumeThread", code));
  }
  thread.reset();

  // The child owns its copies from here on.
  stdin_handle.reset();
  out_pipe.write.reset();
  err_pipe.write.reset();

  const auto start = Clock::now();
  const bool streaming = on_stdout != nullptr || on_stderr != nullptr;
  const bool limited = opts.max_capture_bytes > 0;
  std::size_t total_captured = 0;
  bool truncated = false;

  ProcessResult result;
  ReadSink out_sink;
  out_sink.handle = out_pipe.read.get();
  if (streaming) {
    out_sink.line_cb = const_cast<LineCallback*>(on_stdout);
    if (out_sink.line_cb != nullptr && *out_sink.line_cb) {
      out_sink.splitter = std::make_unique<detail::LineSplitter>([&out_sink](LineEvent&& event) {
        event.line = sanitize_output(event.line);
        (*out_sink.line_cb)(event);
      });
    }
  } else {
    out_sink.capture = &result.stdout_text;
  }

  ReadSink err_sink;
  if (merged) {
    err_sink.eof = true;
  } else {
    err_sink.handle = err_pipe.read.get();
    if (streaming) {
      err_sink.line_cb = const_cast<LineCallback*>(on_stderr);
      if (err_sink.line_cb != nullptr && *err_sink.line_cb) {
        err_sink.splitter =
            std::make_unique<detail::LineSplitter>([&err_sink](LineEvent&& event) {
              event.line = sanitize_output(event.line);
              (*err_sink.line_cb)(event);
            });
      }
    } else {
      err_sink.capture = &result.stderr_text;
    }
  }

  const bool has_timeout = opts.timeout.count() > 0;
  const auto deadline = start + opts.timeout;
  bool timed_out = false;
  bool cancelled = false;
  bool process_exited = false;
  DWORD exit_code = 0;
  ProcessError stop_reason = ProcessError::None;

  try {
    for (;;) {
      if (opts.cancel != nullptr && opts.cancel->cancelled.load()) {
        cancelled = true;
        break;
      }
      if (has_timeout && Clock::now() >= deadline) {
        timed_out = true;
        break;
      }

      if (!pump(out_sink, limited, total_captured, opts.max_capture_bytes, truncated) ||
          !pump(err_sink, limited, total_captured, opts.max_capture_bytes, truncated)) {
        stop_reason = ProcessError::IoError;
        break;
      }

      const DWORD wait_state = WaitForSingleObject(process.get(), 0);
      if (wait_state == WAIT_FAILED) {
        stop_reason = ProcessError::WaitFailed;
        break;
      }
      if (wait_state == WAIT_OBJECT_0 && !process_exited) {
        process_exited = true;
        if (!GetExitCodeProcess(process.get(), &exit_code)) {
          stop_reason = ProcessError::WaitFailed;
          break;
        }
      }
      if (process_exited && out_sink.eof && err_sink.eof) {
        break;
      }

      int wait_ms = kPollSliceMs;
      if (has_timeout) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - Clock::now())
                                   .count();
        if (remaining <= 0) {
          timed_out = true;
          break;
        }
        if (remaining < wait_ms) {
          wait_ms = static_cast<int>(remaining);
        }
      }
      const DWORD wait_result =
          WaitForSingleObject(process.get(), static_cast<DWORD>(wait_ms));
      if (wait_result == WAIT_FAILED) {
        stop_reason = ProcessError::WaitFailed;
        break;
      }
    }

    if (timed_out || cancelled || stop_reason != ProcessError::None) {
      terminate_process_tree(process.get(), job.get());
      if (GetExitCodeProcess(process.get(), &exit_code)) {
        process_exited = true;
      }
      // Preserve output that was already in the pipes before termination.
      pump(out_sink, limited, total_captured, opts.max_capture_bytes, truncated);
      pump(err_sink, limited, total_captured, opts.max_capture_bytes, truncated);
      if (streaming) {
        if (out_sink.splitter) out_sink.splitter->flush();
        if (err_sink.splitter) err_sink.splitter->flush();
      }
    } else if (!process_exited) {
      if (WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 ||
          !GetExitCodeProcess(process.get(), &exit_code)) {
        stop_reason = ProcessError::WaitFailed;
      } else {
        process_exited = true;
      }
    }
  } catch (...) {
    terminate_process_tree(process.get(), job.get());
    throw;
  }

  if (process_exited) {
    result.exit_code = static_cast<int>(exit_code);
  } else {
    result.exit_code = -1;
  }
  if (!streaming) {
    result.stdout_text = sanitize_output(result.stdout_text);
    result.stderr_text = sanitize_output(result.stderr_text);
  }
  result.truncated = truncated;
  result.duration_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();

  if (timed_out) {
    result.error = ProcessError::Timeout;
    result.detail = "timed out after " + std::to_string(opts.timeout.count()) + " ms";
  } else if (cancelled) {
    result.error = ProcessError::Cancelled;
    result.detail = "cancelled";
  } else if (stop_reason != ProcessError::None) {
    result.error = stop_reason;
    if (stop_reason == ProcessError::IoError) {
      result.detail = "pipe read failed";
    } else {
      result.detail = "WaitForSingleObject/GetExitCodeProcess failed";
    }
  }
  return result;
}

}  // namespace

ProcessResult run(const std::vector<std::string>& argv, const ProcessOptions& opts) {
  return run_impl(argv, opts, nullptr, nullptr);
}

ProcessResult run_streaming(const std::vector<std::string>& argv, const ProcessOptions& opts,
                            const LineCallback& on_stdout, const LineCallback& on_stderr) {
  return run_impl(argv, opts, &on_stdout, &on_stderr);
}

}  // namespace ft::platform
