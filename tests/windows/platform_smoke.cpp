// Windows process-layer smoke test. It runs without GoogleTest and without a
// POSIX shell, so it can be executed under Wine from a Linux cross build.
//
// The same executable acts as the parent test driver and, when invoked with
// "--child <mode>", as a deterministic helper process.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "platform/process.h"

using namespace ft::platform;
using namespace std::chrono_literals;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* expression, int line) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::printf("FAIL line %d: %s\n", line, expression);
    std::fflush(stdout);
  }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

void set_binary_stdio() {
  const int stdout_result = _setmode(_fileno(stdout), _O_BINARY);
  const int stderr_result = _setmode(_fileno(stderr), _O_BINARY);
  (void)stdout_result;
  (void)stderr_result;
}

std::wstring module_path() {
  std::wstring buffer(32768, L'\0');
  const DWORD length =
      GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || static_cast<std::size_t>(length) >= buffer.size()) {
    return {};
  }
  buffer.resize(static_cast<std::size_t>(length));
  return buffer;
}

std::string module_path_utf8() {
  const std::wstring wide = module_path();
  if (wide.empty()) {
    return {};
  }
  const int needed =
      WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                          nullptr, nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed), '\0');
  const int written = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                          out.data(), needed, nullptr, nullptr);
  if (written <= 0) {
    return {};
  }
  out.resize(static_cast<std::size_t>(written));
  return out;
}

std::wstring quote_argument(const std::wstring& argument) {
  if (argument.empty()) {
    return L"\"\"";
  }
  const bool needs_quotes = argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
  if (!needs_quotes) {
    return argument;
  }

  std::wstring out;
  out.push_back(L'"');
  std::size_t backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    if (c == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
      out.push_back(L'"');
      backslashes = 0;
      continue;
    }
    out.append(backslashes, L'\\');
    backslashes = 0;
    out.push_back(c);
  }
  out.append(backslashes * 2, L'\\');
  out.push_back(L'"');
  return out;
}

void write_pid_file(const std::string& path, DWORD pid) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << pid << '\n';
}

bool read_pid_file(const std::string& path, DWORD& pid) {
  for (int attempt = 0; attempt < 200; ++attempt) {
    std::ifstream in(path);
    if (in >> pid) {
      return true;
    }
    Sleep(10);
  }
  return false;
}

bool process_alive(DWORD pid) {
  const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (process == nullptr) {
    return false;
  }
  const bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
  CloseHandle(process);
  return alive;
}

bool wait_until_gone(DWORD pid) {
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (!process_alive(pid)) {
      return true;
    }
    Sleep(10);
  }
  return false;
}

int run_child(int argc, char** argv) {
  set_binary_stdio();
  if (argc < 3) {
    return 2;
  }
  const std::string mode = argv[2];

  if (mode == "echo") {
    std::fputs("child-out\n", stdout);
    std::fputs("child-err\n", stderr);
    std::fflush(stdout);
    std::fflush(stderr);
    return 0;
  }
  if (mode == "exit7") {
    std::fputs("child-exit7\n", stdout);
    std::fflush(stdout);
    return 7;
  }
  if (mode == "flood") {
    const char* block = "012345678901234567890123456789012345678901234567890123456789";
    for (int i = 0; i < 20000; ++i) {
      std::fwrite(block, 1, 60, stdout);
    }
    for (int i = 0; i < 20000; ++i) {
      std::fwrite(block, 1, 60, stderr);
    }
    std::fflush(stdout);
    std::fflush(stderr);
    return 0;
  }
  if (mode == "sleep") {
    Sleep(30000);
    return 0;
  }
  if (mode == "before-timeout") {
    std::fputs("before-timeout\n", stdout);
    std::fflush(stdout);
    Sleep(30000);
    return 0;
  }
  if (mode == "close-pipes") {
    CloseHandle(GetStdHandle(STD_OUTPUT_HANDLE));
    CloseHandle(GetStdHandle(STD_ERROR_HANDLE));
    Sleep(30000);
    return 0;
  }
  if (mode == "stream") {
    std::fwrite("one\ntwo\r", 1, 8, stdout);
    std::fflush(stdout);
    Sleep(50);
    std::fwrite("three\r\nfour", 1, 11, stdout);
    std::fflush(stdout);
    return 0;
  }
  if (mode == "sanitize") {
    const unsigned char data[] = {'a', 0, 'b', 0xFF, '\n'};
    std::fwrite(data, 1, sizeof(data), stdout);
    std::fflush(stdout);
    return 0;
  }
  if (mode == "announce") {
    if (argc < 4) {
      return 2;
    }
    write_pid_file(argv[3], GetCurrentProcessId());
    std::fputs("ready\n", stdout);
    std::fflush(stdout);
    Sleep(30000);
    return 0;
  }
  if (mode == "tree") {
    if (argc < 4) {
      return 2;
    }
    const std::wstring self = module_path();
    if (self.empty()) {
      return 3;
    }
    std::wstring command = quote_argument(self) + L" --child sleep";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                        &startup, &child)) {
      std::fprintf(stderr, "tree child spawn failed: %lu\n", GetLastError());
      return 3;
    }
    write_pid_file(argv[3], child.dwProcessId);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    Sleep(30000);
    return 0;
  }
  return 2;
}

ProcessOptions default_options() {
  ProcessOptions options;
  options.timeout = 10s;
  return options;
}

std::vector<std::string> self_args(const std::string& self,
                                   std::initializer_list<std::string> args) {
  std::vector<std::string> argv;
  argv.push_back(self);
  argv.insert(argv.end(), args.begin(), args.end());
  return argv;
}

long long elapsed_ms(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

void test_spawn_capture(const std::string& self) {
  {
    const auto result = run({}, default_options());
    CHECK(result.error == ProcessError::EmptyArgv);
  }

  {
    const auto start = std::chrono::steady_clock::now();
    const auto result = run({"C:\\nonexistent\\ft-does-not-exist.exe"}, default_options());
    CHECK(result.error == ProcessError::ToolNotFound);
    CHECK(result.detail.find("ft-does-not-exist") != std::string::npos);
    CHECK(result.detail.find("PATH") != std::string::npos);
    CHECK(elapsed_ms(start) < 5000);
  }

  {
    const auto result = run(self_args(self, {"--child", "echo"}), default_options());
    CHECK(result.error == ProcessError::None);
    CHECK(result.exit_code == 0);
    CHECK(result.stdout_text == "child-out\n");
    CHECK(result.stderr_text == "child-err\n");
    CHECK(!result.truncated);
  }

  {
    const auto result = run(self_args(self, {"--child", "exit7"}), default_options());
    CHECK(result.error == ProcessError::None);
    CHECK(result.exit_code == 7);
    CHECK(result.stdout_text == "child-exit7\n");
  }

  {
    ProcessOptions options = default_options();
    options.merge_stderr = true;
    const auto result = run(self_args(self, {"--child", "echo"}), options);
    CHECK(result.error == ProcessError::None);
    CHECK(result.stdout_text == "child-out\nchild-err\n");
    CHECK(result.stderr_text.empty());
  }

  {
    ProcessOptions options = default_options();
    options.timeout = 20s;
    const auto start = std::chrono::steady_clock::now();
    const auto result = run(self_args(self, {"--child", "flood"}), options);
    const auto elapsed = elapsed_ms(start);
    CHECK(result.error == ProcessError::None);
    CHECK(result.exit_code == 0);
    CHECK(result.stdout_text.size() == 20000u * 60u);
    CHECK(result.stderr_text.size() == 20000u * 60u);
    CHECK(elapsed < 15000);
  }

  {
    ProcessOptions options = default_options();
    options.max_capture_bytes = 5;
    const auto result = run(self_args(self, {"--child", "echo"}), options);
    CHECK(result.error == ProcessError::None);
    CHECK(result.truncated);
    CHECK(result.stdout_text.size() + result.stderr_text.size() == 5u);
  }
}

void test_timeout_cancel_tree(const std::string& self) {
  {
    ProcessOptions options = default_options();
    options.timeout = 300ms;
    const auto start = std::chrono::steady_clock::now();
    const auto result = run(self_args(self, {"--child", "before-timeout"}), options);
    CHECK(result.error == ProcessError::Timeout);
    CHECK(result.detail.find("timed out after 300 ms") != std::string::npos);
    CHECK(result.stdout_text.find("before-timeout") != std::string::npos);
    CHECK(elapsed_ms(start) < 5000);
  }

  {
    ProcessOptions options = default_options();
    options.timeout = 300ms;
    const auto start = std::chrono::steady_clock::now();
    const auto result = run(self_args(self, {"--child", "close-pipes"}), options);
    CHECK(result.error == ProcessError::Timeout);
    CHECK(elapsed_ms(start) < 5000);
  }

  {
    CancelToken token;
    std::thread canceller([&token] {
      std::this_thread::sleep_for(200ms);
      token.cancelled.store(true);
    });
    ProcessOptions options = default_options();
    options.cancel = &token;
    const auto start = std::chrono::steady_clock::now();
    const auto result = run(self_args(self, {"--child", "sleep"}), options);
    canceller.join();
    CHECK(result.error == ProcessError::Cancelled);
    CHECK(elapsed_ms(start) < 5000);
  }

  {
    CancelToken token;
    token.cancelled.store(true);
    ProcessOptions options = default_options();
    options.cancel = &token;
    const auto result = run(self_args(self, {"--child", "echo"}), options);
    CHECK(result.error == ProcessError::Cancelled);
    CHECK(result.stdout_text.empty());
  }

  {
    const std::string pid_file = "ft_windows_smoke_tree.pid";
    std::remove(pid_file.c_str());
    ProcessOptions options = default_options();
    options.timeout = 1500ms;
    const auto start = std::chrono::steady_clock::now();
    const auto result = run(self_args(self, {"--child", "tree", pid_file}), options);
    CHECK(result.error == ProcessError::Timeout);
    CHECK(elapsed_ms(start) < 8000);

    DWORD child_pid = 0;
    CHECK(read_pid_file(pid_file, child_pid));
    if (child_pid != 0) {
      CHECK(wait_until_gone(child_pid));
    }
    std::remove(pid_file.c_str());
  }
}

void test_streaming(const std::string& self) {
  {
    std::vector<std::string> lines;
    const auto result = run_streaming(
        self_args(self, {"--child", "stream"}), default_options(),
        [&lines](const LineEvent& event) {
          lines.push_back(event.line + (event.trailing_cr ? "<CR>" : "<LF>"));
        },
        nullptr);
    CHECK(result.error == ProcessError::None);
    CHECK(lines.size() == 4u);
    if (lines.size() == 4u) {
      CHECK(lines[0] == "one<LF>");
      CHECK(lines[1] == "two<CR>");
      CHECK(lines[2] == "three<LF>");
      CHECK(lines[3] == "four<LF>");
    }
    CHECK(result.stdout_text.empty());
  }

  {
    std::vector<std::string> out;
    std::vector<std::string> err;
    const auto result = run_streaming(
        self_args(self, {"--child", "echo"}), default_options(),
        [&out](const LineEvent& event) { out.push_back(event.line); },
        [&err](const LineEvent& event) { err.push_back(event.line); });
    CHECK(result.error == ProcessError::None);
    CHECK(out.size() == 1u && out[0] == "child-out");
    CHECK(err.size() == 1u && err[0] == "child-err");
  }

  {
    std::vector<std::string> lines;
    ProcessOptions options = default_options();
    options.merge_stderr = true;
    const auto result = run_streaming(
        self_args(self, {"--child", "echo"}), options,
        [&lines](const LineEvent& event) { lines.push_back(event.line); }, nullptr);
    CHECK(result.error == ProcessError::None);
    CHECK(lines.size() == 2u);
    if (lines.size() == 2u) {
      CHECK(lines[0] == "child-out");
      CHECK(lines[1] == "child-err");
    }
  }

  {
    ProcessOptions options = default_options();
    options.max_capture_bytes = 4;
    std::string collected;
    const auto result = run_streaming(
        self_args(self, {"--child", "stream"}), options,
        [&collected](const LineEvent& event) { collected += event.line + "|"; }, nullptr);
    CHECK(result.error == ProcessError::None);
    CHECK(!result.truncated);
    CHECK(collected == "one|two|three|four|");
  }

  {
    const std::string pid_file = "ft_windows_smoke_announce.pid";
    std::remove(pid_file.c_str());
    bool threw = false;
    try {
      run_streaming(
          self_args(self, {"--child", "announce", pid_file}), default_options(),
          [](const LineEvent&) { throw std::runtime_error("callback exploded"); }, nullptr);
    } catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);

    DWORD child_pid = 0;
    CHECK(read_pid_file(pid_file, child_pid));
    if (child_pid != 0) {
      CHECK(wait_until_gone(child_pid));
    }
    std::remove(pid_file.c_str());
  }
}

void test_text_helpers(const std::string& self) {
  {
    const auto result = run(self_args(self, {"--child", "sanitize"}), default_options());
    CHECK(result.error == ProcessError::None);
    CHECK(result.stdout_text == "ab\xEF\xBF\xBD\n");
  }

  {
    const auto lines = split_lines("a\nb\r\nc\rd");
    CHECK(lines.size() == 4u);
    if (lines.size() == 4u) {
      CHECK(lines[0].line == "a" && !lines[0].trailing_cr);
      CHECK(lines[1].line == "b" && !lines[1].trailing_cr);
      CHECK(lines[2].line == "c" && lines[2].trailing_cr);
      CHECK(lines[3].line == "d" && !lines[3].trailing_cr);
    }
    CHECK(split_lines("").empty());
  }

  {
    std::string raw = "ok";
    raw.push_back('\0');
    raw += "bad";
    raw.push_back(static_cast<char>(0xFF));
    raw += "end";
    raw += "\xE4\xB8\xAD";
    const std::string clean = sanitize_output(raw);
    CHECK(clean.find('\0') == std::string::npos);
    CHECK(clean.find("\xEF\xBF\xBD") != std::string::npos);
    CHECK(clean.find("\xE4\xB8\xAD") != std::string::npos);
    CHECK(clean == "okbad\xEF\xBF\xBD" "end\xE4\xB8\xAD");
  }
}

int run_parent() {
  const std::string self = module_path_utf8();
  if (self.empty()) {
    std::fprintf(stderr, "windows smoke: could not resolve own executable path\n");
    return 1;
  }

  test_spawn_capture(self);
  test_timeout_cancel_tree(self);
  test_streaming(self);
  test_text_helpers(self);

  if (g_failures != 0) {
    std::printf("windows platform smoke: %d of %d checks failed\n", g_failures, g_checks);
    return 1;
  }
  std::printf("windows platform smoke: %d checks passed\n", g_checks);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "--child") == 0) {
    return run_child(argc, argv);
  }
  return run_parent();
}
