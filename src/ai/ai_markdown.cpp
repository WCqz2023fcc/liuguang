#include "ai/ai_markdown.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <utility>

namespace ft::ai {
namespace {

std::string trim_copy(std::string_view value) {
  const auto not_space = [](unsigned char character) {
    return std::isspace(character) == 0;
  };
  const auto begin = std::find_if(value.begin(), value.end(), not_space);
  if (begin == value.end()) {
    return {};
  }
  const auto end = std::find_if(value.rbegin(), value.rend(), not_space).base();
  return std::string(begin, end);
}

std::vector<std::string> split_lines(std::string_view markdown) {
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start <= markdown.size()) {
    const std::size_t newline = markdown.find('\n', start);
    const std::size_t end = newline == std::string_view::npos ? markdown.size() : newline;
    std::string_view line = markdown.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    lines.emplace_back(line);
    if (newline == std::string_view::npos) {
      break;
    }
    start = newline + 1;
  }
  if (!markdown.empty() && markdown.back() == '\n' && !lines.empty() && lines.back().empty()) {
    lines.pop_back();
  }
  return lines;
}

struct Fence {
  char character = '`';
  std::size_t length = 0;
  std::string language;
};

std::optional<Fence> opening_fence(std::string_view line) {
  std::size_t indent = 0;
  while (indent < line.size() && indent < 4 && line[indent] == ' ') {
    ++indent;
  }
  if (indent >= 4 || indent >= line.size()) {
    return std::nullopt;
  }
  const char character = line[indent];
  if (character != '`' && character != '~') {
    return std::nullopt;
  }
  std::size_t end = indent;
  while (end < line.size() && line[end] == character) {
    ++end;
  }
  const std::size_t length = end - indent;
  if (length < 3) {
    return std::nullopt;
  }
  // A backtick fence's info string cannot contain another backtick.
  if (character == '`' && line.find('`', end) != std::string_view::npos) {
    return std::nullopt;
  }
  const std::string info = trim_copy(line.substr(end));
  std::string language = info;
  const std::size_t space = language.find_first_of(" \t");
  if (space != std::string::npos) {
    language.resize(space);
  }
  return Fence{character, length, std::move(language)};
}

bool closing_fence(std::string_view line, const Fence& fence) {
  std::size_t indent = 0;
  while (indent < line.size() && indent < 4 && line[indent] == ' ') {
    ++indent;
  }
  if (indent >= 4) {
    return false;
  }
  std::size_t end = indent;
  while (end < line.size() && line[end] == fence.character) {
    ++end;
  }
  if (end - indent < fence.length) {
    return false;
  }
  for (std::size_t index = end; index < line.size(); ++index) {
    if (!std::isspace(static_cast<unsigned char>(line[index]))) {
      return false;
    }
  }
  return true;
}

struct ListMarker {
  bool ordered = false;
  int indent = 0;
  std::string marker;
  std::size_t text_offset = 0;
};

std::optional<ListMarker> list_marker(std::string_view line) {
  std::size_t indent = 0;
  while (indent < line.size() &&
         (line[indent] == ' ' || line[indent] == '\t')) {
    ++indent;
  }
  if (indent >= line.size()) {
    return std::nullopt;
  }
  const std::size_t marker_start = indent;
  if (line[indent] == '-' || line[indent] == '*' || line[indent] == '+') {
    std::size_t end = indent + 1;
    if (end >= line.size() || (line[end] != ' ' && line[end] != '\t')) {
      return std::nullopt;
    }
    while (end < line.size() && (line[end] == ' ' || line[end] == '\t')) {
      ++end;
    }
    ListMarker marker;
    marker.ordered = false;
    marker.indent = static_cast<int>(marker_start / 2);
    marker.marker = "•";
    marker.text_offset = end;
    return marker;
  }
  if (std::isdigit(static_cast<unsigned char>(line[indent])) == 0) {
    return std::nullopt;
  }
  std::size_t end = indent;
  while (end < line.size() &&
         std::isdigit(static_cast<unsigned char>(line[end])) != 0) {
    ++end;
  }
  if (end >= line.size() || (line[end] != '.' && line[end] != ')')) {
    return std::nullopt;
  }
  const std::string number = std::string(line.substr(indent, end - indent));
  ++end;
  if (end >= line.size() || (line[end] != ' ' && line[end] != '\t')) {
    return std::nullopt;
  }
  while (end < line.size() && (line[end] == ' ' || line[end] == '\t')) {
    ++end;
  }
  ListMarker marker;
  marker.ordered = true;
  marker.indent = static_cast<int>(marker_start / 2);
  marker.marker = number + ".";
  marker.text_offset = end;
  return marker;
}

struct Heading {
  int level = 0;
  std::string text;
};

std::optional<Heading> heading(std::string_view line) {
  std::size_t indent = 0;
  while (indent < line.size() && indent < 4 && line[indent] == ' ') {
    ++indent;
  }
  std::size_t hashes = indent;
  while (hashes < line.size() && line[hashes] == '#') {
    ++hashes;
  }
  const std::size_t level = hashes - indent;
  if (level == 0 || level > 6) {
    return std::nullopt;
  }
  if (hashes < line.size() && line[hashes] != ' ' && line[hashes] != '\t') {
    return std::nullopt;
  }
  std::string text = trim_copy(line.substr(hashes));
  const auto trailing_hashes = [&text] {
    std::size_t end = text.size();
    while (end > 0 && text[end - 1] == '#') {
      --end;
    }
    if (end == text.size()) {
      return;
    }
    if (end == 0 || text[end - 1] == ' ' || text[end - 1] == '\t') {
      text.erase(end);
      while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.pop_back();
      }
    }
  };
  trailing_hashes();
  return Heading{static_cast<int>(level), std::move(text)};
}

std::string html_escape(std::string_view value) {
  std::string output;
  output.reserve(value.size());
  for (const char character : value) {
    switch (character) {
      case '&':
        output += "&amp;";
        break;
      case '<':
        output += "&lt;";
        break;
      case '>':
        output += "&gt;";
        break;
      case '"':
        output += "&quot;";
        break;
      default:
        output.push_back(character);
        break;
    }
  }
  return output;
}

bool ascii_space(char character) {
  return std::isspace(static_cast<unsigned char>(character)) != 0;
}

bool emphasis_opener(std::string_view text, std::size_t position,
                     std::size_t length) {
  return position + length < text.size() &&
         !ascii_space(text[position + length]);
}

bool emphasis_closer(std::string_view text, std::size_t position) {
  return position > 0 && !ascii_space(text[position - 1]);
}

bool intraword_underscore(std::string_view text, std::size_t position,
                          std::size_t run) {
  return position > 0 && position + run < text.size() &&
         std::isalnum(static_cast<unsigned char>(text[position - 1])) != 0 &&
         std::isalnum(static_cast<unsigned char>(text[position + run])) != 0;
}

std::size_t find_matching(std::string_view text, std::size_t start,
                          std::string_view marker) {
  std::size_t position = start;
  while ((position = text.find(marker, position)) != std::string_view::npos) {
    std::size_t backslashes = 0;
    while (position > backslashes && text[position - 1 - backslashes] == '\\') {
      ++backslashes;
    }
    if (backslashes % 2 == 0) {
      return position;
    }
    position += marker.size();
  }
  return std::string_view::npos;
}

std::string render_inline_impl(std::string_view text, const InlineMarkdownStyle& style,
                               int depth);

std::string code_span_html(std::string_view code, const InlineMarkdownStyle& style) {
  return "<span style=\"font-family:monospace; background-color:" +
         html_escape(style.code_background) + "; color:" +
         html_escape(style.code_color) + "\">" + html_escape(code) + "</span>";
}

std::string link_html(std::string_view label, std::string url,
                      const InlineMarkdownStyle& style, int depth) {
  url = trim_copy(url);
  if (url.size() >= 2 && url.front() == '<' && url.back() == '>') {
    url = trim_copy(std::string_view(url).substr(1, url.size() - 2));
  }
  const std::size_t title_space = url.find_first_of(" \t");
  if (title_space != std::string::npos) {
    url.resize(title_space);
  }
  std::string lower_url = url;
  std::transform(lower_url.begin(), lower_url.end(), lower_url.begin(),
                 [](unsigned char character) {
                   return static_cast<char>(std::tolower(character));
                 });
  const bool web_link = (lower_url.rfind("http://", 0) == 0 ||
                         lower_url.rfind("https://", 0) == 0) &&
                        url.size() > 8;
  std::string label_html = render_inline_impl(label, style, depth + 1);
  if (!web_link) {
    return label_html;
  }
  return "<a href=\"" + html_escape(url) + "\"><span style=\"color:" +
         html_escape(style.link_color) + "\">" + label_html + "</span></a>";
}

std::string render_inline_impl(std::string_view text, const InlineMarkdownStyle& style,
                               int depth) {
  if (depth > 8) {
    return html_escape(text);
  }
  std::string output;
  output.reserve(text.size() + 16);
  std::size_t index = 0;
  while (index < text.size()) {
    const char character = text[index];
    if (character == '\\' && index + 1 < text.size() &&
        std::ispunct(static_cast<unsigned char>(text[index + 1])) != 0) {
      output += html_escape(text.substr(index + 1, 1));
      index += 2;
      continue;
    }

    if (character == '`') {
      std::size_t ticks = 1;
      while (index + ticks < text.size() && text[index + ticks] == '`') {
        ++ticks;
      }
      const std::string marker(ticks, '`');
      const std::size_t close = find_matching(text, index + ticks, marker);
      if (close != std::string_view::npos) {
        std::string_view code = text.substr(index + ticks, close - index - ticks);
        if (code.size() >= 2 && code.front() == ' ' && code.back() == ' ' &&
            !std::all_of(code.begin(), code.end(), ascii_space)) {
          code.remove_prefix(1);
          code.remove_suffix(1);
        }
        output += code_span_html(code, style);
        index = close + ticks;
        continue;
      }
      output += html_escape(text.substr(index, ticks));
      index += ticks;
      continue;
    }

    if (character == '[') {
      std::size_t label_end = index + 1;
      int brackets = 1;
      while (label_end < text.size() && brackets > 0) {
        if (text[label_end] == '\\' && label_end + 1 < text.size()) {
          label_end += 2;
          continue;
        }
        if (text[label_end] == '[') {
          ++brackets;
        } else if (text[label_end] == ']') {
          --brackets;
        }
        if (brackets > 0) {
          ++label_end;
        }
      }
      if (brackets == 0 && label_end + 1 < text.size() &&
          text[label_end + 1] == '(') {
        std::size_t url_end = label_end + 2;
        int parentheses = 1;
        while (url_end < text.size() && parentheses > 0) {
          if (text[url_end] == '\\' && url_end + 1 < text.size()) {
            url_end += 2;
            continue;
          }
          if (text[url_end] == '(') {
            ++parentheses;
          } else if (text[url_end] == ')') {
            --parentheses;
          }
          if (parentheses > 0) {
            ++url_end;
          }
        }
        if (parentheses == 0) {
          output += link_html(
              text.substr(index + 1, label_end - index - 1),
              std::string(text.substr(label_end + 2, url_end - label_end - 2)),
              style, depth);
          index = url_end + 1;
          continue;
        }
      }
      output += "[";
      ++index;
      continue;
    }

    if (character == '*' || character == '_') {
      const char marker_character = character;
      std::size_t run = 1;
      if (index + 1 < text.size() && text[index + 1] == marker_character) {
        run = 2;
      }
      const bool intraword =
          marker_character == '_' && intraword_underscore(text, index, run);
      if (run == 2 && !intraword && emphasis_opener(text, index, 2)) {
        const std::string marker(2, marker_character);
        std::size_t close = find_matching(text, index + 2, marker);
        while (close != std::string_view::npos &&
               (!emphasis_closer(text, close) ||
                (marker_character == '_' &&
                 intraword_underscore(text, close, 2)))) {
          close = find_matching(text, close + 2, marker);
        }
        if (close != std::string_view::npos) {
          output += "<b>" +
                    render_inline_impl(
                        text.substr(index + 2, close - index - 2), style,
                        depth + 1) +
                    "</b>";
          index = close + 2;
          continue;
        }
      } else if (run == 1 && !intraword && emphasis_opener(text, index, 1)) {
        const std::string marker(1, marker_character);
        std::size_t close = find_matching(text, index + 1, marker);
        while (close != std::string_view::npos &&
               (!emphasis_closer(text, close) ||
                (marker_character == '_' &&
                 intraword_underscore(text, close, 1)))) {
          close = find_matching(text, close + 1, marker);
        }
        if (close != std::string_view::npos) {
          output += "<i>" +
                    render_inline_impl(
                        text.substr(index + 1, close - index - 1), style,
                        depth + 1) +
                    "</i>";
          index = close + 1;
          continue;
        }
      }
      output += marker_character;
      ++index;
      continue;
    }

    const std::size_t special = text.find_first_of("\\`[*_", index + 1);
    const std::size_t end =
        special == std::string_view::npos ? text.size() : special;
    output += html_escape(text.substr(index, end - index));
    index = end;
  }
  return output;
}

}  // namespace

std::vector<MarkdownBlock> parse_markdown_blocks(std::string_view markdown) {
  std::vector<MarkdownBlock> blocks;
  const std::vector<std::string> lines = split_lines(markdown);
  for (std::size_t index = 0; index < lines.size();) {
    const std::string& line = lines[index];
    if (const auto fence = opening_fence(line); fence.has_value()) {
      MarkdownBlock block;
      block.kind = MarkdownBlockKind::Code;
      block.language = fence->language;
      block.closed = false;
      std::string code;
      std::size_t cursor = index + 1;
      for (; cursor < lines.size(); ++cursor) {
        if (closing_fence(lines[cursor], *fence)) {
          block.closed = true;
          ++cursor;
          break;
        }
        if (!code.empty()) {
          code.push_back('\n');
        }
        code += lines[cursor];
      }
      block.text = std::move(code);
      blocks.push_back(std::move(block));
      index = cursor;
      continue;
    }

    if (trim_copy(line).empty()) {
      MarkdownBlock block;
      block.kind = MarkdownBlockKind::Blank;
      blocks.push_back(std::move(block));
      ++index;
      continue;
    }
    if (const auto value = heading(line); value.has_value()) {
      MarkdownBlock block;
      block.kind = MarkdownBlockKind::Heading;
      block.level = value->level;
      block.text = value->text;
      blocks.push_back(std::move(block));
      ++index;
      continue;
    }
    if (const auto marker = list_marker(line); marker.has_value()) {
      MarkdownBlock block;
      block.kind = MarkdownBlockKind::ListItem;
      block.level = marker->indent;
      block.ordered = marker->ordered;
      block.marker = marker->marker;
      block.text = line.substr(marker->text_offset);
      blocks.push_back(std::move(block));
      ++index;
      continue;
    }

    MarkdownBlock block;
    block.kind = MarkdownBlockKind::Paragraph;
    block.text = line;
    blocks.push_back(std::move(block));
    ++index;
  }
  return blocks;
}

std::string render_inline_markdown(std::string_view text,
                                   const InlineMarkdownStyle& style) {
  return render_inline_impl(text, style, 0);
}

}  // namespace ft::ai
