#include "platform/process_text.h"

#include <utility>
#include <vector>

namespace ft::platform::detail {

LineSplitter::LineSplitter(std::function<void(LineEvent)> emit) : emit_(std::move(emit)) {}

void LineSplitter::feed(const char* data, std::size_t size) {
  for (std::size_t i = 0; i < size; ++i) {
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
      buffer_.push_back(c);
      if (buffer_.size() >= kMaxLineBytes) {
        emit_line(false);
      }
    }
  }
}

void LineSplitter::flush() {
  if (pending_cr_) {
    pending_cr_ = false;
    emit_line(true);
  }
  if (!buffer_.empty()) {
    emit_line(false);
  }
}

void LineSplitter::emit_line(bool trailing_cr) {
  emit_(LineEvent{std::move(buffer_), trailing_cr});
  buffer_.clear();
}

bool valid_utf8_at(const std::string& text, std::size_t index, std::size_t& length) {
  const auto byte = [&](std::size_t offset) {
    return static_cast<unsigned char>(text[index + offset]);
  };
  const unsigned char first = byte(0);
  if (first < 0x80) {
    length = 1;
    return true;
  }

  int continuation_bytes = 0;
  unsigned int codepoint = 0;
  if ((first & 0xE0) == 0xC0) {
    continuation_bytes = 1;
    codepoint = first & 0x1F;
  } else if ((first & 0xF0) == 0xE0) {
    continuation_bytes = 2;
    codepoint = first & 0x0F;
  } else if ((first & 0xF8) == 0xF0) {
    continuation_bytes = 3;
    codepoint = first & 0x07;
  } else {
    return false;
  }

  if (index + static_cast<std::size_t>(continuation_bytes) >= text.size()) {
    return false;
  }
  for (int k = 1; k <= continuation_bytes; ++k) {
    const unsigned char next = byte(static_cast<std::size_t>(k));
    if ((next & 0xC0) != 0x80) {
      return false;
    }
    codepoint = (codepoint << 6) | (next & 0x3F);
  }
  if (continuation_bytes == 1 && codepoint < 0x80) return false;
  if (continuation_bytes == 2 && codepoint < 0x800) return false;
  if (continuation_bytes == 3 && codepoint < 0x10000) return false;
  if (codepoint > 0x10FFFF) return false;
  if (codepoint >= 0xD800 && codepoint <= 0xDFFF) return false;
  length = static_cast<std::size_t>(continuation_bytes) + 1;
  return true;
}

}  // namespace ft::platform::detail

namespace ft::platform {

std::vector<LineEvent> split_lines(const std::string& data) {
  std::vector<LineEvent> lines;
  detail::LineSplitter splitter([&lines](LineEvent&& event) { lines.push_back(std::move(event)); });
  splitter.feed(data.data(), data.size());
  splitter.flush();
  return lines;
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
    std::size_t length = 0;
    if (detail::valid_utf8_at(data, i, length)) {
      out.append(data, i, length);
      i += length;
    } else {
      out.append(kReplacement, 3);
      ++i;
    }
  }
  return out;
}

}  // namespace ft::platform
