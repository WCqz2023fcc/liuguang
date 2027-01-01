#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ft::ai {

// One line from the `dsh --profile liuguang --json` event stream.
enum class EventKind {
  Session,
  Text,
  ToolCall,
  ToolResult,
  Final,
  Error,
  Status,
  Thinking,
  Unknown,
  Invalid,
};

struct Event {
  EventKind kind = EventKind::Unknown;
  std::string session_id;
  std::string text;
  std::string call_id;
  std::string tool;
  std::string input;
  std::string status;
  std::string result;
  std::string error;
  std::string reason;
  std::string raw;
};

[[nodiscard]] Event parse_event_line(std::string_view line);

enum class ChatRole { User, Assistant, Tool };

struct ChatMessage {
  ChatRole role = ChatRole::User;
  std::string kind;  // "text", "final" or "tool"
  std::string text;
  std::string tool;
  std::string call_id;
  std::string input;
  std::string status;
  std::string result;
  std::string error;
};

// UI-facing conversation accumulator. It only mirrors what DSH reported; the
// agent loop itself remains entirely inside DSH.
class Conversation {
 public:
  void clear();
  // Starts a new model turn while keeping the visible transcript and session.
  void begin_run();
  void add_user(std::string text);
  void apply(const Event& event);
  // Replace the visible transcript with messages loaded from a persisted DSH
  // session. The session id keeps the next run in the same DSH conversation.
  void load_history(std::vector<ChatMessage> messages, std::string session_id);

  [[nodiscard]] const std::vector<ChatMessage>& messages() const { return messages_; }
  [[nodiscard]] const std::string& session_id() const { return session_id_; }
  [[nodiscard]] bool final_received() const { return final_received_; }
  [[nodiscard]] const std::string& final_text() const { return final_text_; }
  [[nodiscard]] const std::string& final_reason() const { return final_reason_; }
  [[nodiscard]] const std::string& runner_error() const { return runner_error_; }

  void record_runner_error(std::string message) { runner_error_ = std::move(message); }

 private:
  std::vector<ChatMessage> messages_;
  std::unordered_map<std::string, std::size_t> calls_;
  std::string session_id_;
  std::string final_text_;
  std::string final_reason_;
  std::string runner_error_;
  bool final_received_ = false;
};

}  // namespace ft::ai
