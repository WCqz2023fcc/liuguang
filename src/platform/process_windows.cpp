#include "platform/process.h"

namespace ft::platform {

// Windows runtime implementation is deferred (POSIX-only release); this
// skeleton keeps the interface and Windows compilation alive.
std::vector<LineEvent> split_lines(const std::string& data) {
  std::vector<LineEvent> out;
  std::string cur;
  bool pending_cr = false;
  for (char c : data) {
    if (pending_cr) {
      pending_cr = false;
      if (c == '\n') {
        out.push_back({std::move(cur), false});
        cur.clear();
        continue;
      }
      out.push_back({std::move(cur), true});
      cur.clear();
    }
    if (c == '\n') {
      out.push_back({std::move(cur), false});
      cur.clear();
    } else if (c == '\r') {
      pending_cr = true;
    } else {
      cur.push_back(c);
    }
  }
  if (pending_cr) {
    out.push_back({std::move(cur), true});
    cur.clear();
  } else if (!cur.empty()) {
    out.push_back({std::move(cur), false});
  }
  return out;
}

std::string sanitize_output(const std::string& data) {
  std::string out;
  out.reserve(data.size());
  for (char c : data) {
    if (c != '\0') out.push_back(c);
  }
  return out;
}

ProcessResult run(const std::vector<std::string>&, const ProcessOptions&) {
  ProcessResult r;
  r.error = ProcessError::SpawnFailed;
  r.detail = "not implemented on this platform";
  return r;
}

ProcessResult run_streaming(const std::vector<std::string>&, const ProcessOptions&,
                            const LineCallback&, const LineCallback&) {
  return run({}, {});
}

}  // namespace ft::platform
