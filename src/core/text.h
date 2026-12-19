#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ft::core {

inline bool is_ascii_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

inline std::string_view trim_ascii(std::string_view text) {
  while (!text.empty() && is_ascii_space(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && is_ascii_space(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

// Return at most max_bytes bytes without cutting a UTF-8 sequence. Assumes
// text is valid UTF-8 (the process layer sanitizes tool output first).
inline std::string_view truncate_utf8_prefix(std::string_view text, std::size_t max_bytes) {
  if (text.size() <= max_bytes) {
    return text;
  }
  std::size_t cut = max_bytes;
  while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
    --cut;
  }
  return text.substr(0, cut);
}

// Split text into lines. '\n', "\r\n" and lone '\r' all terminate a line.
inline std::vector<std::string> split_text_lines(std::string_view text) {
  std::vector<std::string> lines;
  std::string current;
  bool pending_cr = false;
  for (char c : text) {
    if (pending_cr) {
      pending_cr = false;
      if (c == '\n') {
        lines.push_back(std::move(current));
        current.clear();
        continue;
      }
      lines.push_back(std::move(current));
      current.clear();
    }
    if (c == '\n') {
      lines.push_back(std::move(current));
      current.clear();
    } else if (c == '\r') {
      pending_cr = true;
    } else {
      current.push_back(c);
    }
  }
  if (pending_cr) {
    lines.push_back(std::move(current));
  } else if (!current.empty()) {
    lines.push_back(std::move(current));
  }
  return lines;
}

inline std::vector<std::string> split_whitespace(std::string_view text) {
  std::vector<std::string> tokens;
  std::size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && is_ascii_space(text[i])) {
      ++i;
    }
    if (i >= text.size()) {
      break;
    }
    const std::size_t start = i;
    while (i < text.size() && !is_ascii_space(text[i])) {
      ++i;
    }
    tokens.emplace_back(text.substr(start, i - start));
  }
  return tokens;
}

// Return the last max_lines lines of text, capped at max_chars characters.
// Used to keep raw tool output in error context bounded.
inline std::string tail_output(std::string_view text, std::size_t max_lines = 8,
                               std::size_t max_chars = 2000) {
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  if (text.empty()) {
    return {};
  }

  const auto lines = split_text_lines(text);
  const std::size_t first = lines.size() > max_lines ? lines.size() - max_lines : 0;
  std::string out;
  for (std::size_t i = first; i < lines.size(); ++i) {
    if (i != first) {
      out.push_back('\n');
    }
    out += lines[i];
  }
  if (out.size() > max_chars) {
    std::size_t start = out.size() - max_chars;
    // Do not start in the middle of a UTF-8 sequence.
    while (start < out.size() && (static_cast<unsigned char>(out[start]) & 0xC0) == 0x80) {
      ++start;
    }
    out.erase(0, start);
    out.insert(0, "...");
  }
  return out;
}

inline bool is_safe_shell_char(char c) {
  const auto byte = static_cast<unsigned char>(c);
  return std::isalnum(byte) != 0 || c == '_' || c == '-' || c == '.' || c == '/' || c == ':' ||
         c == '@' || c == '%' || c == '+' || c == '=' || c == ',';
}

inline std::string shell_quote(std::string_view arg) {
  if (arg.empty()) {
    return "''";
  }
  bool safe = true;
  for (char c : arg) {
    if (!is_safe_shell_char(c)) {
      safe = false;
      break;
    }
  }
  if (safe) {
    return std::string(arg);
  }

  std::string out;
  out.push_back('\'');
  for (char c : arg) {
    if (c == '\'') {
      out += "'\\''";
    } else {
      out.push_back(c);
    }
  }
  out.push_back('\'');
  return out;
}

// Shell-quote argv for display (dry-run and error context). This is display
// only, so it uses POSIX quoting regardless of the host platform.
inline std::string format_argv(const std::vector<std::string>& argv) {
  std::string out;
  for (std::size_t i = 0; i < argv.size(); ++i) {
    if (i != 0) {
      out.push_back(' ');
    }
    out += shell_quote(argv[i]);
  }
  return out;
}

}  // namespace ft::core
