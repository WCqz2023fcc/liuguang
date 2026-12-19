#include "platform/process.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <spawn.h>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace ft::platform {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaxLineBytes = 1024 * 1024;
constexpr int kPollSliceMs = 20;
constexpr int kCancelPollMs = 1000;
constexpr int kTermGraceMs = 500;

// Incremental line splitter: '\n', "\r\n" and lone '\r' all end a line.
class LineSplitter {
 public:
  explicit LineSplitter(std::function<void(LineEvent)> emit) : emit_(std::move(emit)) {}

  void feed(const char* data, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
      const char c = data[i];
      if (pending_cr_) {
        pending_cr_ = false;
        if (c == '\n') {
          emit_line(false);
          continue;
        }
        emit_line(true);
      }
      if (c == '\n') {
        emit_line(false);
      } else if (c == '\r') {
        pending_cr_ = true;
      } else {
        buf_.push_back(c);
        if (buf_.size() >= kMaxLineBytes) {
          emit_line(false);
        }
      }
    }
  }

  void flush() {
    if (pending_cr_) {
      pending_cr_ = false;
      emit_line(true);
    }
    if (!buf_.empty()) {
      emit_line(false);
    }
  }

 private:
  void emit_line(bool trailing_cr) {
    emit_(LineEvent{std::move(buf_), trailing_cr});
    buf_.clear();
  }

  std::string buf_;
  bool pending_cr_ = false;
  std::function<void(LineEvent)> emit_;
};

int decode_exit_status(int status) {
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  if (WIFSIGNALED(status)) {
    return 128 + WTERMSIG(status);
  }
  return -1;
}

bool valid_utf8_at(const std::string& s, std::size_t i, std::size_t& len) {
  const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
  const unsigned char b0 = byte(i);
  if (b0 < 0x80) {
    len = 1;
    return true;
  }
  int need = 0;
  unsigned int cp = 0;
  if ((b0 & 0xE0) == 0xC0) {
    need = 1;
    cp = b0 & 0x1F;
  } else if ((b0 & 0xF0) == 0xE0) {
    need = 2;
    cp = b0 & 0x0F;
  } else if ((b0 & 0xF8) == 0xF0) {
    need = 3;
    cp = b0 & 0x07;
  } else {
    return false;
  }
  if (i + static_cast<std::size_t>(need) >= s.size()) {
    return false;
  }
  for (int k = 1; k <= need; ++k) {
    const unsigned char cb = byte(i + static_cast<std::size_t>(k));
    if ((cb & 0xC0) != 0x80) {
      return false;
    }
    cp = (cp << 6) | (cb & 0x3F);
  }
  if (need == 1 && cp < 0x80) return false;
  if (need == 2 && cp < 0x800) return false;
  if (need == 3 && cp < 0x10000) return false;
  if (cp > 0x10FFFF) return false;
  if (cp >= 0xD800 && cp <= 0xDFFF) return false;
  len = static_cast<std::size_t>(need) + 1;
  return true;
}

struct Pipe {
  int r = -1;
  int w = -1;
};

bool make_pipe(Pipe& p) {
  int fds[2];
  if (pipe(fds) != 0) return false;
  p.r = fds[0];
  p.w = fds[1];
  fcntl(p.r, F_SETFD, FD_CLOEXEC);
  fcntl(p.w, F_SETFD, FD_CLOEXEC);
  return true;
}

void close_fd(int& fd) {
  if (fd >= 0) {
    close(fd);
    fd = -1;
  }
}

ProcessResult fail(ProcessError err, std::string detail) {
  ProcessResult r;
  r.error = err;
  r.detail = std::move(detail);
  return r;
}

struct ReadSink {
  int fd = -1;
  std::string* capture = nullptr;
  LineCallback* line_cb = nullptr;
  std::unique_ptr<LineSplitter> splitter;
  bool eof = false;
};

// Returns false on a fatal read error.
bool drain(ReadSink& sink, bool limit_enabled, std::size_t& total_captured,
           std::size_t max_capture, bool& truncated) {
  if (sink.eof || sink.fd < 0) return true;
  char buf[65536];
  std::size_t budget = 256 * 1024;
  while (budget > 0) {
    const ssize_t n = read(sink.fd, buf, sizeof(buf));
    if (n > 0) {
      const std::size_t un = static_cast<std::size_t>(n);
      budget = un >= budget ? 0 : budget - un;
      if (sink.splitter) {
        sink.splitter->feed(buf, static_cast<std::size_t>(n));
      }
      if (sink.capture && limit_enabled) {
        const std::size_t room = max_capture > total_captured ? max_capture - total_captured : 0;
        if (un <= room) {
          sink.capture->append(buf, un);
          total_captured += un;
        } else {
          if (room > 0) {
            sink.capture->append(buf, room);
            total_captured += room;
          }
          truncated = true;
        }
      }
      continue;
    }
    if (n == 0) {
      sink.eof = true;
      if (sink.splitter) {
        sink.splitter->flush();
      }
      break;
    }
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
    return false;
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

  Pipe out_pipe;
  Pipe err_pipe;
  if (!make_pipe(out_pipe)) {
    return fail(ProcessError::IoError, std::string("pipe: ") + std::strerror(errno));
  }
  const bool merged = opts.merge_stderr;
  if (!merged && !make_pipe(err_pipe)) {
    close_fd(out_pipe.r);
    close_fd(out_pipe.w);
    return fail(ProcessError::IoError, std::string("pipe: ") + std::strerror(errno));
  }

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, out_pipe.w, STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, merged ? out_pipe.w : err_pipe.w, STDERR_FILENO);
  posix_spawn_file_actions_addclose(&actions, out_pipe.r);
  posix_spawn_file_actions_addclose(&actions, out_pipe.w);
  if (!merged) {
    posix_spawn_file_actions_addclose(&actions, err_pipe.r);
    posix_spawn_file_actions_addclose(&actions, err_pipe.w);
  }

  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&attr, 0);

  std::vector<char*> cargv;
  cargv.reserve(argv.size() + 1);
  for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
  cargv.push_back(nullptr);

  pid_t pid = -1;
  const int rc = posix_spawnp(&pid, argv[0].c_str(), &actions, &attr, cargv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  close_fd(out_pipe.w);
  close_fd(err_pipe.w);

  if (rc != 0) {
    close_fd(out_pipe.r);
    close_fd(err_pipe.r);
    const bool not_found = rc == ENOENT;
    std::string detail =
        std::string("failed to spawn '") + argv[0] + "': " + std::strerror(rc);
    if (not_found) {
      const char* path = std::getenv("PATH");
      detail += std::string("; PATH=") + (path != nullptr ? path : "<unset>");
    }
    return fail(not_found ? ProcessError::ToolNotFound : ProcessError::SpawnFailed,
                std::move(detail));
  }

  const auto start = Clock::now();

  fcntl(out_pipe.r, F_SETFL, fcntl(out_pipe.r, F_GETFL) | O_NONBLOCK);
  if (!merged) {
    fcntl(err_pipe.r, F_SETFL, fcntl(err_pipe.r, F_GETFL) | O_NONBLOCK);
  }

  const bool streaming = on_stdout != nullptr || on_stderr != nullptr;
  const bool limited = opts.max_capture_bytes > 0;
  std::size_t total_captured = 0;
  bool truncated = false;

  ProcessResult result;

  ReadSink out_sink;
  out_sink.fd = out_pipe.r;
  if (streaming) {
    out_sink.line_cb = const_cast<LineCallback*>(on_stdout);
    if (out_sink.line_cb && *out_sink.line_cb) {
      out_sink.splitter = std::make_unique<LineSplitter>([&out_sink](LineEvent&& e) {
        e.line = sanitize_output(e.line);
        (*out_sink.line_cb)(e);
      });
    }
  } else {
    out_sink.capture = &result.stdout_text;
  }

  ReadSink err_sink;
  err_sink.fd = merged ? -1 : err_pipe.r;
  if (merged) err_sink.eof = true;
  if (streaming) {
    if (!merged) {
      err_sink.line_cb = const_cast<LineCallback*>(on_stderr);
      if (err_sink.line_cb && *err_sink.line_cb) {
        err_sink.splitter = std::make_unique<LineSplitter>([&err_sink](LineEvent&& e) {
          e.line = sanitize_output(e.line);
          (*err_sink.line_cb)(e);
        });
      }
    }
  } else if (!merged) {
    err_sink.capture = &result.stderr_text;
  }

  const bool has_timeout = opts.timeout.count() > 0;
  const auto deadline = start + opts.timeout;

  ProcessError stop_reason = ProcessError::None;
  bool cancelled = false;
  bool timed_out = false;
  bool exited = false;
  bool reaped = false;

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
      if (out_sink.eof && err_sink.eof) {
        if (!exited) {
          int status = 0;
          const pid_t w = waitpid(pid, &status, WNOHANG);
          if (w == pid) {
            exited = true;
            reaped = true;
            result.exit_code = decode_exit_status(status);
          } else if (w < 0 && errno != EINTR) {
            stop_reason = ProcessError::WaitFailed;
            break;
          }
        }
        if (exited) break;
      }

      pollfd fds[2];
      nfds_t nfds = 0;
      int out_idx = -1;
      int err_idx = -1;
      if (!out_sink.eof) {
        out_idx = static_cast<int>(nfds);
        fds[nfds++] = {out_sink.fd, POLLIN, 0};
      }
      if (!err_sink.eof) {
        err_idx = static_cast<int>(nfds);
        fds[nfds++] = {err_sink.fd, POLLIN, 0};
      }

      int wait_ms = kPollSliceMs;
      if (has_timeout) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (remaining < wait_ms) wait_ms = remaining < 0 ? 0 : static_cast<int>(remaining);
      }
      if (opts.cancel != nullptr) wait_ms = std::min(wait_ms, kCancelPollMs);

      const int prc = poll(fds, nfds, wait_ms);
      if (prc < 0) {
        if (errno == EINTR) continue;
        stop_reason = ProcessError::IoError;
        break;
      }
      if (prc == 0) continue;

      if (out_idx >= 0 && (fds[out_idx].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
        if (!drain(out_sink, limited, total_captured, opts.max_capture_bytes, truncated)) {
          stop_reason = ProcessError::IoError;
          break;
        }
      }
      if (err_idx >= 0 && (fds[err_idx].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
        if (!drain(err_sink, limited, total_captured, opts.max_capture_bytes, truncated)) {
          stop_reason = ProcessError::IoError;
          break;
        }
      }
    }

    if (cancelled || timed_out || stop_reason == ProcessError::IoError) {
      // Escalate: SIGTERM to the process group, grace period, then SIGKILL.
      kill(-pid, SIGTERM);
      const auto grace_deadline = Clock::now() + std::chrono::milliseconds(kTermGraceMs);
      int status = 0;
      for (;;) {
        const pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
          reaped = true;
          break;
        }
        if (w < 0 && errno != EINTR) break;
        if (Clock::now() >= grace_deadline) break;
        usleep(10 * 1000);
      }
      if (!reaped) {
        kill(-pid, SIGKILL);
        for (;;) {
          const pid_t w = waitpid(pid, &status, 0);
          if (w == pid) {
            reaped = true;
            break;
          }
          if (w < 0 && errno == EINTR) continue;
          break;
        }
      }
      if (reaped) result.exit_code = decode_exit_status(status);
      // Collect lines the child wrote before dying (e.g. handler output on TERM).
      drain(out_sink, limited, total_captured, opts.max_capture_bytes, truncated);
      drain(err_sink, limited, total_captured, opts.max_capture_bytes, truncated);
      if (streaming) {
        if (out_sink.splitter) out_sink.splitter->flush();
        if (err_sink.splitter) err_sink.splitter->flush();
      }
    } else if (!exited) {
      // Could not tell whether the child exited; reap it before returning.
      int status = 0;
      pid_t w;
      do {
        w = waitpid(pid, &status, 0);
      } while (w < 0 && errno == EINTR);
      if (w != pid) {
        stop_reason = ProcessError::WaitFailed;
      } else {
        reaped = true;
        result.exit_code = decode_exit_status(status);
      }
    }
  } catch (...) {
    if (!reaped) {
      kill(-pid, SIGKILL);
      int status = 0;
      while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
      }
    }
    close_fd(out_pipe.r);
    close_fd(err_pipe.r);
    throw;
  }

  close_fd(out_pipe.r);
  close_fd(err_pipe.r);

  if (!streaming) {
    result.stdout_text = sanitize_output(result.stdout_text);
    result.stderr_text = sanitize_output(result.stderr_text);
  }

  result.truncated = truncated;
  const auto end = Clock::now();
  result.duration_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();

  if (timed_out) {
    result.error = ProcessError::Timeout;
    result.detail = "timed out after " + std::to_string(opts.timeout.count()) + " ms";
  } else if (cancelled) {
    result.error = ProcessError::Cancelled;
    result.detail = "cancelled";
  } else if (stop_reason != ProcessError::None) {
    result.error = stop_reason;
    result.detail = stop_reason == ProcessError::IoError ? "pipe read failed" : "waitpid failed";
  }
  return result;
}

}  // namespace

std::vector<LineEvent> split_lines(const std::string& data) {
  std::vector<LineEvent> out;
  LineSplitter splitter([&out](LineEvent&& e) { out.push_back(std::move(e)); });
  splitter.feed(data.data(), data.size());
  splitter.flush();
  return out;
}

std::string sanitize_output(const std::string& data) {
  static constexpr char kReplacement[] = "\xEF\xBF\xBD";
  std::string out;
  out.reserve(data.size());
  for (std::size_t i = 0; i < data.size();) {
    if (data[i] == '\0') {
      ++i;
      continue;
    }
    std::size_t len = 0;
    if (valid_utf8_at(data, i, len)) {
      out.append(data, i, len);
      i += len;
    } else {
      out.append(kReplacement, 3);
      ++i;
    }
  }
  return out;
}

ProcessResult run(const std::vector<std::string>& argv, const ProcessOptions& opts) {
  return run_impl(argv, opts, nullptr, nullptr);
}

ProcessResult run_streaming(const std::vector<std::string>& argv, const ProcessOptions& opts,
                            const LineCallback& on_stdout, const LineCallback& on_stderr) {
  return run_impl(argv, opts, &on_stdout, &on_stderr);
}

}  // namespace ft::platform
