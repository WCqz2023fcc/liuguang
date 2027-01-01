#include "ai/ai_events.h"

#include <algorithm>
#include <utility>

#include <nlohmann/json.hpp>

namespace ft::ai {
namespace {

std::string string_or(const nlohmann::json& object, const char* key,
                      std::string fallback = {}) {
  const auto found = object.find(key);
  if (found == object.end() || found->is_null()) {
    return fallback;
  }
  if (found->is_string()) {
    return found->get<std::string>();
  }
  return found->dump();
}

}  // namespace

Event parse_event_line(std::string_view line) {
  Event event;
  while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
    line.remove_suffix(1);
  }
  if (line.empty()) {
    return event;
  }

  nlohmann::json document;
  try {
    document = nlohmann::json::parse(line);
  } catch (const std::exception&) {
    event.kind = EventKind::Invalid;
    event.raw = std::string(line.substr(0, std::min<std::size_t>(line.size(), 2048)));
    return event;
  }
  if (!document.is_object()) {
    event.kind = EventKind::Invalid;
    event.raw = std::string(line.substr(0, std::min<std::size_t>(line.size(), 2048)));
    return event;
  }

  const std::string type = document.value("type", std::string());
  if (type == "session") {
    event.kind = EventKind::Session;
    event.session_id = string_or(document, "sessionId");
  } else if (type == "text") {
    event.kind = EventKind::Text;
    event.text = string_or(document, "text");
  } else if (type == "tool_call") {
    event.kind = EventKind::ToolCall;
    event.call_id = string_or(document, "callId");
    event.tool = string_or(document, "tool");
    event.input = string_or(document, "input", "{}");
  } else if (type == "tool_result") {
    event.kind = EventKind::ToolResult;
    event.call_id = string_or(document, "callId");
    event.status = string_or(document, "status", "completed");
    event.result = string_or(document, "result");
    const auto error = document.find("error");
    if (error != document.end() && error->is_object()) {
      const std::string name = string_or(*error, "name");
      const std::string code = string_or(*error, "code");
      const std::string reason = string_or(*error, "reason");
      event.error = name;
      if (!code.empty()) {
        event.error += (event.error.empty() ? "" : " / ") + code;
      }
      if (!reason.empty()) {
        event.error += (event.error.empty() ? "" : ": ") + reason;
      }
    }
  } else if (type == "final") {
    event.kind = EventKind::Final;
    event.session_id = string_or(document, "sessionId");
    event.text = string_or(document, "text");
    const auto reason = document.find("reason");
    if (reason != document.end() && reason->is_object()) {
      event.reason = string_or(*reason, "kind");
    }
  } else if (type == "error") {
    event.kind = EventKind::Error;
    event.text = string_or(document, "message");
  } else if (type == "status") {
    event.kind = EventKind::Status;
    event.status = string_or(document, "phase");
  } else if (type == "thinking") {
    event.kind = EventKind::Thinking;
    event.text = string_or(document, "text");
  } else {
    event.kind = EventKind::Unknown;
    event.raw = type;
  }
  return event;
}

void Conversation::clear() {
  messages_.clear();
  calls_.clear();
  session_id_.clear();
  final_text_.clear();
  final_reason_.clear();
  runner_error_.clear();
  final_received_ = false;
}

void Conversation::begin_run() {
  calls_.clear();
  final_text_.clear();
  final_reason_.clear();
  runner_error_.clear();
  final_received_ = false;
}

void Conversation::load_history(std::vector<ChatMessage> messages, std::string session_id) {
  clear();
  messages_ = std::move(messages);
  session_id_ = std::move(session_id);
  for (std::size_t index = 0; index < messages_.size(); ++index) {
    if (messages_[index].role == ChatRole::Tool && !messages_[index].call_id.empty()) {
      calls_[messages_[index].call_id] = index;
    }
  }
}

void Conversation::add_user(std::string text) {
  ChatMessage message;
  message.role = ChatRole::User;
  message.kind = "text";
  message.text = std::move(text);
  messages_.push_back(std::move(message));
}

void Conversation::apply(const Event& event) {
  switch (event.kind) {
    case EventKind::Session:
      if (!event.session_id.empty()) {
        session_id_ = event.session_id;
      }
      return;
    case EventKind::Text:
      if (event.text.empty()) {
        return;
      }
      {
        ChatMessage message;
        message.role = ChatRole::Assistant;
        message.kind = "text";
        message.text = event.text;
        messages_.push_back(std::move(message));
      }
      return;
    case EventKind::ToolCall: {
      const auto found = calls_.find(event.call_id);
      if (found != calls_.end()) {
        ChatMessage& message = messages_[found->second];
        message.tool = event.tool;
        message.input = event.input;
        message.status = "running";
        return;
      }
      ChatMessage message;
      message.role = ChatRole::Tool;
      message.kind = "tool";
      message.tool = event.tool;
      message.call_id = event.call_id;
      message.input = event.input;
      message.status = "running";
      calls_[event.call_id] = messages_.size();
      messages_.push_back(std::move(message));
      return;
    }
    case EventKind::ToolResult: {
      const auto found = calls_.find(event.call_id);
      if (found == calls_.end()) {
        ChatMessage message;
        message.role = ChatRole::Tool;
        message.kind = "tool";
        message.call_id = event.call_id;
        message.status = event.status.empty() ? "completed" : event.status;
        message.result = event.result;
        message.error = event.error;
        calls_[event.call_id] = messages_.size();
        messages_.push_back(std::move(message));
        return;
      }
      ChatMessage& message = messages_[found->second];
      message.status = event.status.empty() ? "completed" : event.status;
      message.result = event.result;
      message.error = event.error;
      return;
    }
    case EventKind::Final: {
      final_received_ = true;
      final_reason_ = event.reason;
      final_text_ = event.text;
      if (!event.session_id.empty()) {
        session_id_ = event.session_id;
      }
      if (!event.text.empty()) {
        // A streamed/committed text event can be byte-capped by DSH while the
        // final event is lossless. Replace a trailing assistant message when it
        // is exactly or a prefix of the final text instead of leaving a
        // truncated duplicate above the complete answer.
        ChatMessage* last_assistant =
            !messages_.empty() && messages_.back().role == ChatRole::Assistant
                ? &messages_.back()
                : nullptr;
        const bool prefix = last_assistant != nullptr &&
                            event.text.size() >= last_assistant->text.size() &&
                            event.text.compare(0, last_assistant->text.size(),
                                               last_assistant->text) == 0;
        if (prefix) {
          last_assistant->text = event.text;
          last_assistant->kind = "final";
        } else {
          ChatMessage message;
          message.role = ChatRole::Assistant;
          message.kind = "final";
          message.text = event.text;
          messages_.push_back(std::move(message));
        }
      }
      return;
    }
    case EventKind::Error:
      if (!event.text.empty()) {
        runner_error_ = event.text;
      }
      return;
    case EventKind::Status:
    case EventKind::Thinking:
    case EventKind::Unknown:
    case EventKind::Invalid:
      return;
  }
}

}  // namespace ft::ai
