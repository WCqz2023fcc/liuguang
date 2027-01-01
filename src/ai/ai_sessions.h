#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "ai/ai_events.h"
#include "ai/ai_paths.h"

namespace ft::ai {

struct SessionSummary {
  std::string id;
  std::string title;
  std::string path;
  long long created_at_ms = 0;
  long long updated_at_ms = 0;
  std::size_t message_count = 0;
};

struct SessionLoadResult {
  bool ok = true;
  std::string error;
  std::string id;
  std::vector<ChatMessage> messages;
};

// Liuguang's profile writes plaintext JSONL sessions (compression:none) so
// its own history view can read them without depending on DSH internals.
// Files from other encodings or malformed rows are skipped, never fatal.
[[nodiscard]] std::vector<SessionSummary> list_sessions(const Paths& paths,
                                                         std::size_t limit = 100);
[[nodiscard]] SessionLoadResult load_session(const Paths& paths, std::string_view id);

}  // namespace ft::ai
