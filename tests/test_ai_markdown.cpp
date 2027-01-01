#include <gtest/gtest.h>

#include <string>

#include "ai/ai_markdown.h"

using namespace ft::ai;

TEST(AiMarkdown, ParsesHeadingsListsParagraphsAndInlineMarkup) {
  const std::string markdown =
      "# 标题\n"
      "\n"
      "普通 **粗体**、`行内代码` 与 [链接](https://example.com)\n"
      "- 第一项\n"
      "- 第二项\n"
      "1. 有序一\n"
      "2. 有序二\n";
  const std::vector<MarkdownBlock> blocks = parse_markdown_blocks(markdown);
  ASSERT_GE(blocks.size(), 7U);
  EXPECT_EQ(blocks[0].kind, MarkdownBlockKind::Heading);
  EXPECT_EQ(blocks[0].level, 1);
  EXPECT_EQ(blocks[0].text, "标题");
  EXPECT_EQ(blocks[1].kind, MarkdownBlockKind::Blank);
  EXPECT_EQ(blocks[2].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[2].text,
            "普通 **粗体**、`行内代码` 与 [链接](https://example.com)");
  EXPECT_EQ(blocks[3].kind, MarkdownBlockKind::ListItem);
  EXPECT_FALSE(blocks[3].ordered);
  EXPECT_EQ(blocks[3].marker, "•");
  EXPECT_EQ(blocks[3].text, "第一项");
  EXPECT_EQ(blocks[4].text, "第二项");
  EXPECT_EQ(blocks[5].kind, MarkdownBlockKind::ListItem);
  EXPECT_TRUE(blocks[5].ordered);
  EXPECT_EQ(blocks[5].marker, "1.");
  EXPECT_EQ(blocks[5].text, "有序一");
}

TEST(AiMarkdown, ParsesFencedCodeVerbatim) {
  const std::string markdown =
      "输出如下：\n"
      "```cpp\n"
      "int main() {\n"
      "  return **0**;\n"
      "}\n"
      "```\n"
      "结束\n";
  const std::vector<MarkdownBlock> blocks = parse_markdown_blocks(markdown);
  ASSERT_EQ(blocks.size(), 3U);
  EXPECT_EQ(blocks[0].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[1].kind, MarkdownBlockKind::Code);
  EXPECT_EQ(blocks[1].language, "cpp");
  EXPECT_TRUE(blocks[1].closed);
  EXPECT_EQ(blocks[1].text, "int main() {\n  return **0**;\n}");
  EXPECT_EQ(blocks[2].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[2].text, "结束");
}

TEST(AiMarkdown, KeepsUnclosedCodeFenceWhileStreaming) {
  const std::string partial = "开始\n```bash\necho first\n";
  const std::vector<MarkdownBlock> blocks = parse_markdown_blocks(partial);
  ASSERT_EQ(blocks.size(), 2U);
  EXPECT_EQ(blocks[0].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[1].kind, MarkdownBlockKind::Code);
  EXPECT_FALSE(blocks[1].closed);
  EXPECT_EQ(blocks[1].language, "bash");
  EXPECT_EQ(blocks[1].text, "echo first");

  const std::vector<MarkdownBlock> grown =
      parse_markdown_blocks("开始\n```bash\necho first\necho second\n```\n");
  ASSERT_EQ(grown.size(), 2U);
  EXPECT_TRUE(grown[1].closed);
  EXPECT_EQ(grown[1].text, "echo first\necho second");
}

TEST(AiMarkdown, PreservesPlainTextLinesBlankLinesAndCrlf) {
  const std::string markdown = "line one\r\n\r\nline two\r\n";
  const std::vector<MarkdownBlock> blocks = parse_markdown_blocks(markdown);
  ASSERT_EQ(blocks.size(), 3U);
  EXPECT_EQ(blocks[0].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[0].text, "line one");
  EXPECT_EQ(blocks[1].kind, MarkdownBlockKind::Blank);
  EXPECT_EQ(blocks[2].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[2].text, "line two");
}

TEST(AiMarkdown, NonMarkdownCharactersRemainUntouched) {
  const std::string markdown = "12 * 3 = 36 and a_b_c\nplain # not a heading";
  const std::vector<MarkdownBlock> blocks = parse_markdown_blocks(markdown);
  ASSERT_EQ(blocks.size(), 2U);
  EXPECT_EQ(blocks[0].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[0].text, "12 * 3 = 36 and a_b_c");
  EXPECT_EQ(blocks[1].kind, MarkdownBlockKind::Paragraph);
  EXPECT_EQ(blocks[1].text, "plain # not a heading");
}

TEST(AiMarkdown, InlineMarkupEscapesHtmlAndStylesCodeAndLinks) {
  InlineMarkdownStyle style;
  style.link_color = "#AABBCC";
  style.code_background = "#112233";
  style.code_color = "#DDEEFF";
  const std::string html = render_inline_markdown(
      "a < b & **粗体** `x < y` [链接](https://example.com/a?b=1&c=2)", style);
  EXPECT_NE(html.find("a &lt; b &amp; "), std::string::npos);
  EXPECT_NE(html.find("<b>粗体</b>"), std::string::npos);
  EXPECT_NE(html.find("background-color:#112233"), std::string::npos);
  EXPECT_NE(html.find("color:#DDEEFF"), std::string::npos);
  EXPECT_NE(html.find("x &lt; y</span>"), std::string::npos);
  EXPECT_NE(html.find("href=\"https://example.com/a?b=1&amp;c=2\""),
            std::string::npos);
  EXPECT_NE(html.find("color:#AABBCC"), std::string::npos);
  EXPECT_NE(html.find(">链接</span></a>"), std::string::npos);
}

TEST(AiMarkdown, InlineParserKeepsUnsupportedLinksAndUnmatchedMarkersAsText) {
  const std::string html = render_inline_markdown(
      "[本地](file:///etc/passwd) [坏](javascript:alert(1)) *未闭合");
  EXPECT_EQ(html.find("<a href"), std::string::npos);
  EXPECT_NE(html.find("本地"), std::string::npos);
  EXPECT_NE(html.find("坏"), std::string::npos);
  EXPECT_NE(html.find("*未闭合"), std::string::npos);
}

TEST(AiMarkdown, InlineParserDoesNotTreatArithmeticOrIdentifiersAsEmphasis) {
  const std::string html =
      render_inline_markdown("2 * 3 * 4 and a_b_c plus *斜体* and __粗体__");
  EXPECT_NE(html.find("2 * 3 * 4 and a_b_c plus "), std::string::npos);
  EXPECT_NE(html.find("<i>斜体</i>"), std::string::npos);
  EXPECT_NE(html.find("<b>粗体</b>"), std::string::npos);
}
