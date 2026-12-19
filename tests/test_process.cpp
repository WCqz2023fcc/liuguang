#include <gtest/gtest.h>

#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "platform/process.h"

using namespace ft::platform;
using namespace std::chrono_literals;

namespace {

ProcessOptions default_opts() {
  ProcessOptions o;
  o.timeout = 10s;
  return o;
}

const ProcessOptions kDefaultOpts = default_opts();

long long elapsed_ms(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

}  // namespace

TEST(Process, EmptyArgvFails) {
  const auto r = run({}, kDefaultOpts);
  EXPECT_EQ(r.error, ProcessError::EmptyArgv);
}

TEST(Process, ToolNotFound) {
  const auto r = run({"/nonexistent/ft-does-not-exist"}, kDefaultOpts);
  EXPECT_EQ(r.error, ProcessError::ToolNotFound);
  EXPECT_NE(r.detail.find("ft-does-not-exist"), std::string::npos);
  EXPECT_NE(r.detail.find("PATH"), std::string::npos);
}

TEST(Process, NormalExitCapturesStdout) {
  const auto r = run({"/bin/sh", "-c", "printf 'hello\\n'"}, kDefaultOpts);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_EQ(r.stdout_text, "hello\n");
  EXPECT_FALSE(r.truncated);
}

TEST(Process, NonZeroExitCapturesStderr) {
  const auto r =
      run({"/bin/sh", "-c", "printf 'out\\n'; printf 'err-line\\n' >&2; exit 7"}, kDefaultOpts);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_EQ(r.exit_code, 7);
  EXPECT_EQ(r.stdout_text, "out\n");
  EXPECT_EQ(r.stderr_text, "err-line\n");
}

TEST(Process, MergesStderrWhenRequested) {
  ProcessOptions opts = kDefaultOpts;
  opts.merge_stderr = true;
  const auto r = run({"/bin/sh", "-c", "printf 'a\\n'; printf 'b\\n' >&2"}, opts);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_EQ(r.stdout_text, "a\nb\n");
  EXPECT_TRUE(r.stderr_text.empty());
}

TEST(Process, LargeOutputBothStreamsNoDeadlock) {
  // 1 MiB on each stream; with concurrent reads this must finish quickly.
  const char* script =
      "i=0; while [ $i -lt 20000 ]; do printf "
      "'012345678901234567890123456789012345678901234567890123456789'; "
      "i=$((i+1)); done; "
      "i=0; while [ $i -lt 20000 ]; do printf "
      "'abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij' >&2; "
      "i=$((i+1)); done";
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", script}, kDefaultOpts);
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_EQ(r.exit_code, 0);
  EXPECT_EQ(r.stdout_text.size(), 20000u * 60u);
  EXPECT_EQ(r.stderr_text.size(), 20000u * 60u);
  EXPECT_LT(elapsed, 9000);
}

TEST(Process, TruncatesCaptureAndFlags) {
  ProcessOptions opts = kDefaultOpts;
  opts.max_capture_bytes = 10;
  const auto r = run({"/bin/sh", "-c", "printf '0123456789ABCDEF'"}, opts);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_TRUE(r.truncated);
  EXPECT_EQ(r.stdout_text, "0123456789");
}

TEST(Process, TimeoutKillsProcessAndReports) {
  ProcessOptions opts = kDefaultOpts;
  opts.timeout = 200ms;
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", "sleep 30"}, opts);
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::Timeout);
  EXPECT_LT(elapsed, 5000);
}

TEST(Process, TimeoutStillEnforcedWhenPipesAreClosed) {
  // The child closes both output pipes then keeps running: EOF alone must not
  // make the runner wait forever past the deadline.
  ProcessOptions opts = kDefaultOpts;
  opts.timeout = 200ms;
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", "exec 1>&- 2>&-; sleep 30"}, opts);
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::Timeout);
  EXPECT_LT(elapsed, 5000);
}

TEST(Process, TimeoutKeepsCapturedOutput) {
  ProcessOptions opts = kDefaultOpts;
  opts.timeout = 300ms;
  const auto r = run({"/bin/sh", "-c", "printf 'before-timeout\\n'; sleep 30"}, opts);
  EXPECT_EQ(r.error, ProcessError::Timeout);
  EXPECT_NE(r.stdout_text.find("before-timeout"), std::string::npos);
}

TEST(Process, SendsTermBeforeKill) {
  ProcessOptions opts = kDefaultOpts;
  opts.timeout = 200ms;
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", "trap 'echo caught-term; exit 0' TERM; sleep 30"}, opts);
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::Timeout);
  EXPECT_NE(r.stdout_text.find("caught-term"), std::string::npos);
  EXPECT_LT(elapsed, 1500);  // exits during the TERM grace period
}

TEST(Process, TimeoutKillsDescendantsInGroup) {
  // The shell ignores SIGTERM; the child sleep is in the same process group and
  // must also be gone after the kill escalation.
  const std::filesystem::path pid_file =
      std::filesystem::temp_directory_path() /
      ("ft_test_child_" + std::to_string(::getpid()) + ".pid");
  std::error_code ec;
  std::filesystem::remove(pid_file, ec);

  ProcessOptions opts = kDefaultOpts;
  opts.timeout = 200ms;
  const std::string script = "trap '' TERM; sleep 30 & echo $! > '" + pid_file.string() +
                             "'; wait";
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", script}, opts);
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::Timeout);
  EXPECT_LT(elapsed, 5000);

  // The background sleep should have been killed as part of the process group.
  pid_t child = -1;
  for (int i = 0; i < 100; ++i) {
    std::ifstream in(pid_file);
    if (in >> child) break;
    std::this_thread::sleep_for(10ms);
  }
  ASSERT_GT(child, 0);
  bool alive = true;
  for (int i = 0; i < 100; ++i) {
    if (::kill(child, 0) != 0) {
      alive = false;
      break;
    }
    std::this_thread::sleep_for(10ms);
  }
  EXPECT_FALSE(alive);
  std::filesystem::remove(pid_file, ec);
}

TEST(Process, CancelTokenStopsRunningProcess) {
  CancelToken token;
  ProcessOptions opts = kDefaultOpts;
  opts.cancel = &token;
  std::thread canceller([&token] {
    std::this_thread::sleep_for(200ms);
    token.cancelled.store(true);
  });
  const auto start = std::chrono::steady_clock::now();
  const auto r = run({"/bin/sh", "-c", "sleep 30"}, opts);
  canceller.join();
  const auto elapsed = elapsed_ms(start);
  EXPECT_EQ(r.error, ProcessError::Cancelled);
  EXPECT_LT(elapsed, 5000);
}

TEST(Process, AlreadyCancelledDoesNotSpawn) {
  CancelToken token;
  token.cancelled.store(true);
  ProcessOptions opts = kDefaultOpts;
  opts.cancel = &token;
  const auto r = run({"/bin/sh", "-c", "printf 'should-not-run'"}, opts);
  EXPECT_EQ(r.error, ProcessError::Cancelled);
  EXPECT_TRUE(r.stdout_text.empty());
}

TEST(Process, StreamsLinesWithCrAndLf) {
  std::vector<std::string> lines;
  const auto r = run_streaming(
      {"/bin/sh", "-c", "printf 'one\\ntwo\\rthree\\r\\nfour'"}, kDefaultOpts,
      [&lines](const LineEvent& e) {
        lines.push_back(e.line + (e.trailing_cr ? "<CR>" : "<LF>"));
      },
      nullptr);
  EXPECT_EQ(r.error, ProcessError::None);
  ASSERT_EQ(lines.size(), 4u);
  EXPECT_EQ(lines[0], "one<LF>");
  EXPECT_EQ(lines[1], "two<CR>");
  EXPECT_EQ(lines[2], "three<LF>");
  EXPECT_EQ(lines[3], "four<LF>");
}

TEST(Process, StreamsStderrSeparatelyAndMerged) {
  std::vector<std::string> out;
  std::vector<std::string> err;
  const auto r = run_streaming(
      {"/bin/sh", "-c", "printf 'o1\\n'; printf 'e1\\n' >&2; printf 'o2\\n'"}, kDefaultOpts,
      [&out](const LineEvent& e) { out.push_back(e.line); },
      [&err](const LineEvent& e) { err.push_back(e.line); });
  EXPECT_EQ(r.error, ProcessError::None);
  ASSERT_EQ(out.size(), 2u);
  EXPECT_EQ(out[0], "o1");
  EXPECT_EQ(out[1], "o2");
  ASSERT_EQ(err.size(), 1u);
  EXPECT_EQ(err[0], "e1");
  EXPECT_TRUE(r.stdout_text.empty());
  EXPECT_TRUE(r.stderr_text.empty());

  std::vector<std::string> merged;
  ProcessOptions opts = kDefaultOpts;
  opts.merge_stderr = true;
  const auto rm = run_streaming(
      {"/bin/sh", "-c", "printf 'a\\n'; printf 'b\\n' >&2"}, opts,
      [&merged](const LineEvent& e) { merged.push_back(e.line); }, nullptr);
  EXPECT_EQ(rm.error, ProcessError::None);
  ASSERT_EQ(merged.size(), 2u);
  EXPECT_EQ(merged[0], "a");
  EXPECT_EQ(merged[1], "b");
}

TEST(Process, StreamingIsNotLimitedByCaptureCap) {
  ProcessOptions opts = kDefaultOpts;
  opts.max_capture_bytes = 4;
  std::string collected;
  const auto r = run_streaming(
      {"/bin/sh", "-c", "printf '0123456789\\nabcdefghij\\n'"}, opts,
      [&collected](const LineEvent& e) { collected += e.line + "|"; }, nullptr);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_FALSE(r.truncated);
  EXPECT_EQ(collected, "0123456789|abcdefghij|");
}

TEST(Process, StringAcrossChunksSplitsCrLfCorrectly) {
  // A lone CR at the end of one read must combine with the LF in the next read.
  std::vector<std::string> lines;
  const auto r = run_streaming(
      {"/bin/sh", "-c", "printf 'a\\r'; sleep 0.1; printf '\\nb\\r'; sleep 0.1; printf 'c'"},
      kDefaultOpts,
      [&lines](const LineEvent& e) {
        lines.push_back(e.line + (e.trailing_cr ? "<CR>" : "<LF>"));
      },
      nullptr);
  EXPECT_EQ(r.error, ProcessError::None);
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0], "a<LF>");
  EXPECT_EQ(lines[1], "b<CR>");
  EXPECT_EQ(lines[2], "c<LF>");
}

TEST(Process, StreamingCallbackExceptionKillsAndReapsChild) {
  const std::filesystem::path pid_file =
      std::filesystem::temp_directory_path() /
      ("ft_test_stream_" + std::to_string(::getpid()) + ".pid");
  std::error_code ec;
  std::filesystem::remove(pid_file, ec);

  const std::string script =
      "echo $$ > '" + pid_file.string() + "'; printf 'boom\\n'; sleep 30";
  EXPECT_THROW(
      run_streaming(
          {"/bin/sh", "-c", script}, kDefaultOpts,
          [](const LineEvent&) { throw std::runtime_error("callback exploded"); }, nullptr),
      std::runtime_error);

  pid_t child = -1;
  for (int i = 0; i < 100; ++i) {
    std::ifstream in(pid_file);
    if (in >> child) break;
    std::this_thread::sleep_for(10ms);
  }
  ASSERT_GT(child, 0);

  bool alive = true;
  for (int i = 0; i < 100; ++i) {
    if (::kill(child, 0) != 0) {
      alive = false;
      break;
    }
    std::this_thread::sleep_for(10ms);
  }
  if (alive) {
    ::kill(-child, SIGKILL);
    ::kill(child, SIGKILL);
  }
  EXPECT_FALSE(alive);
  std::filesystem::remove(pid_file, ec);
}

TEST(Process, SanitizesProcessOutput) {
  const auto r = run({"/bin/sh", "-c", "printf 'a\\000b\\377\\n'"}, kDefaultOpts);
  EXPECT_EQ(r.error, ProcessError::None);
  EXPECT_EQ(r.stdout_text, "ab\xEF\xBF\xBD\n");
}

TEST(Process, SplitLinesHandlesAllTerminators) {
  const auto l = split_lines("a\nb\r\nc\rd");
  ASSERT_EQ(l.size(), 4u);
  EXPECT_EQ(l[0].line, "a");
  EXPECT_FALSE(l[0].trailing_cr);
  EXPECT_EQ(l[1].line, "b");
  EXPECT_FALSE(l[1].trailing_cr);
  EXPECT_EQ(l[2].line, "c");
  EXPECT_TRUE(l[2].trailing_cr);
  EXPECT_EQ(l[3].line, "d");
  EXPECT_FALSE(l[3].trailing_cr);
}

TEST(Process, SplitLinesEmptyInput) {
  EXPECT_TRUE(split_lines("").empty());
}

TEST(Process, SplitLinesConsecutiveAndTrailingSeparators) {
  const auto l = split_lines("a\n\nb\r\r");
  ASSERT_EQ(l.size(), 4u);
  EXPECT_EQ(l[0].line, "a");
  EXPECT_EQ(l[1].line, "");
  EXPECT_EQ(l[2].line, "b");
  EXPECT_TRUE(l[2].trailing_cr);
  EXPECT_EQ(l[3].line, "");
  EXPECT_TRUE(l[3].trailing_cr);
}

TEST(Process, SanitizeRemovesNulAndReplacesInvalidUtf8) {
  std::string raw = "ok";
  raw.push_back('\0');
  raw += "bad";
  raw.push_back(static_cast<char>(0xFF));
  raw.push_back(static_cast<char>(0xFE));
  raw += "end";
  raw += "\xE4\xB8\xAD";  // valid UTF-8 for a CJK character
  const std::string clean = sanitize_output(raw);
  EXPECT_EQ(clean.find('\0'), std::string::npos);
  EXPECT_NE(clean.find("\xEF\xBF\xBD"), std::string::npos);
  EXPECT_NE(clean.find("\xE4\xB8\xAD"), std::string::npos);
  EXPECT_NE(clean.find("ok"), std::string::npos);
  EXPECT_NE(clean.find("end"), std::string::npos);
}

TEST(Process, SanitizePreservesValidMultibyte) {
  const std::string valid = "hello 世界 \xF0\x9F\x98\x80";
  EXPECT_EQ(sanitize_output(valid), valid);
}

TEST(Process, SanitizeDoesNotGoOutOfBoundsOnTruncatedSequence) {
  const std::string raw = "x\xE4\xB8";  // truncated 3-byte sequence
  const std::string clean = sanitize_output(raw);
  EXPECT_EQ(clean.rfind('x', 0), 0u);
  EXPECT_NE(clean.find("\xEF\xBF\xBD"), std::string::npos);
}
