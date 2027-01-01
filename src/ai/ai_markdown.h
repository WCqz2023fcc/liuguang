#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ft::ai {

enum class MarkdownBlockKind {
  Blank,
  Paragraph,
  Heading,
  ListItem,
  Code,
};

// A deliberately small, line-oriented Markdown model used by the AI chat.
// It preserves every input line so an incomplete response (including an
// unclosed fenced code block) is still shown in full while it arrives.
struct MarkdownBlock {
  MarkdownBlockKind kind = MarkdownBlockKind::Paragraph;
  std::string text;
  // Heading level (1-6) or list indentation level (spaces / 2).
  int level = 0;
  bool ordered = false;
  // Display marker for list items, for example "•" or "3.".
  std::string marker;
  std::string language;
  bool closed = true;
};

struct InlineMarkdownStyle {
  std::string link_color = "#8AB4FF";
  std::string code_background = "#33415C";
  std::string code_color = "#F4F8FF";
};

[[nodiscard]] std::vector<MarkdownBlock> parse_markdown_blocks(
    std::string_view markdown);

// Converts inline Markdown (bold, italic, code spans, links) into safe Qt
// rich-text HTML. All input is HTML-escaped first; only http/https links become
// anchors. Block markers (headings/lists/code fences) are handled by
// parse_markdown_blocks.
[[nodiscard]] std::string render_inline_markdown(
    std::string_view text,
    const InlineMarkdownStyle& style = InlineMarkdownStyle{});

}  // namespace ft::ai
