#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace ft::platform {

enum class ProcessError {
  None,
  EmptyArgv,
  ToolNotFound,
  SpawnFailed,
  Timeout,
  Cancelled,
  IoError,
  WaitFailed,
};

struct CancelToken {
  std::atomic<bool> cancelled{false};
};

struct ProcessOptions {
  std::chrono::milliseconds timeout{0};  // 0 = no timeout
  std::size_t max_capture_bytes = 4 * 1024 * 1024;
  bool merge_stderr = false;
  const CancelToken* cancel = nullptr;
};

struct ProcessResult {
  ProcessError error = ProcessError::None;
  int exit_code = -1;
  std::string stdout_text;
  std::string stderr_text;
  bool truncated = false;
  long long duration_ms = 0;
  std::string detail;
};

struct LineEvent {
  std::string line;
  bool trailing_cr = false;
};

using LineCallback = std::function<void(const LineEvent&)>;

// Injectable runner used by services and tests in place of calling run()
// directly. Services may invoke the runner concurrently, so implementations
// must be thread-safe.
using Runner = std::function<ProcessResult(const std::vector<std::string>&, const ProcessOptions&)>;

// Split raw bytes into lines on '\n', "\r\n" and lone '\r'.
std::vector<LineEvent> split_lines(const std::string& data);

// Replace NUL bytes and invalid UTF-8 sequences.
std::string sanitize_output(const std::string& data);

// One-shot run: captures stdout/stderr with concurrent reads.
ProcessResult run(const std::vector<std::string>& argv, const ProcessOptions& opts = {});

// Streaming run: invokes callbacks per line; captured output is not buffered.
ProcessResult run_streaming(const std::vector<std::string>& argv,
                            const ProcessOptions& opts,
                            const LineCallback& on_stdout,
                            const LineCallback& on_stderr);

}  // namespace ft::platform
