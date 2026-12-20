#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "platform/process.h"

namespace ft::platform::detail {

constexpr std::size_t kMaxLineBytes = 1024 * 1024;

// Incremental line splitter: '\n', "\r\n" and lone '\r' all end a line.
class LineSplitter {
 public:
  explicit LineSplitter(std::function<void(LineEvent)> emit);

  void feed(const char* data, std::size_t size);
  void flush();

 private:
  void emit_line(bool trailing_cr);

  std::string buffer_;
  bool pending_cr_ = false;
  std::function<void(LineEvent)> emit_;
};

bool valid_utf8_at(const std::string& text, std::size_t index, std::size_t& length);

}  // namespace ft::platform::detail
