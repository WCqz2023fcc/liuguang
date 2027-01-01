#pragma once

#include <string>
#include <string_view>

namespace ft::ai {

// UI-facing one-line summary of a tool call. The raw arguments and result stay
// in the conversation and log files; this type only carries the short Chinese
// sentence shown on the tool card.
struct ToolSummary {
  std::string summary;
  bool failed = false;
  bool running = false;
};

// Summarizes one liuguang_* tool call (and, for Full access, the DSH file/shell
// tools) from the tool arguments, raw tool result and error identity.
[[nodiscard]] ToolSummary summarize_tool_call(std::string_view tool,
                                             std::string_view input_json,
                                             std::string_view result,
                                             std::string_view status,
                                             std::string_view error);

[[nodiscard]] std::string tool_display_name(std::string_view tool);

}  // namespace ft::ai
