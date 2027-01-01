#include "ai/ai_sessions.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <system_error>

#include <nlohmann/json.hpp>

namespace ft::ai {
namespace {

std::string string_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::string text_from_blocks(const nlohmann::json& content) {
  if (!content.is_array()) {
    return {};
  }
  std::string text;
  for (const nlohmann::json& block : content) {
    if (!block.is_object()) {
      continue;
    }
    const std::string type = string_field(block, "type");
    if (type != "text" && type != "input_text" && type != "output_text") {
      continue;
    }
    const std::string piece = string_field(block, "text");
    if (piece.empty()) {
      continue;
    }
    if (!text.empty()) {
      text.push_back('\n');
    }
    text += piece;
  }
  return text;
}

std::string user_display_text(std::string text) {
  const std::string marker = "用户请求：\n";
  if (text.rfind("以下是流光宿主提供的", 0) == 0) {
    const std::size_t position = text.find(marker);
    if (position != std::string::npos) {
      return text.substr(position + marker.size());
    }
  }
  return text;
}

std::string one_line_title(std::string_view text) {
  std::string title;
  bool pending_space = false;
  for (const unsigned char character : text) {
    if (std::isspace(character) != 0) {
      pending_space = !title.empty();
      continue;
    }
    if (pending_space) {
      title.push_back(' ');
      pending_space = false;
    }
    title.push_back(static_cast<char>(character));
    if (title.size() >= 80) {
      break;
    }
  }
  if (title.size() >= 80) {
    title.resize(79);
    while (!title.empty() &&
           (static_cast<unsigned char>(title.back()) & 0xC0U) == 0x80U) {
      title.pop_back();
    }
    title += "…";
  }
  return title;
}

struct ParsedSession {
  SessionSummary summary;
  std::vector<ChatMessage> messages;
};

ParsedSession parse_session_file(const std::filesystem::path& path) {
  ParsedSession parsed;
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return parsed;
  }
  std::string line;
  bool header_seen = false;
  std::map<std::string, std::size_t> calls;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    nlohmann::json row;
    try {
      row = nlohmann::json::parse(line);
    } catch (const std::exception&) {
      continue;
    }
    if (!row.is_object()) {
      continue;
    }
    const std::string type = string_field(row, "type");
    if (!header_seen) {
      if (type != "session") {
        return parsed;
      }
      header_seen = true;
      parsed.summary.id = string_field(row, "id");
      parsed.summary.path = path.string();
      parsed.summary.created_at_ms = row.value("createdAt", 0LL);
      parsed.summary.updated_at_ms = parsed.summary.created_at_ms;
      parsed.summary.title = "未命名会话";
      continue;
    }
    if (row.contains("time") && row["time"].is_number()) {
      parsed.summary.updated_at_ms = row["time"].get<long long>();
    }
    const auto data_found = row.find("data");
    if (data_found == row.end() || !data_found->is_object()) {
      continue;
    }
    const nlohmann::json& data = *data_found;
    if (type == "user/message") {
      const auto source = data.find("source");
      const std::string kind =
          source != data.end() && source->is_object() ? string_field(*source, "kind") : "";
      if (!kind.empty() && kind != "user") {
        continue;
      }
      std::string text = text_from_blocks(data.value("content", nlohmann::json::array()));
      text = user_display_text(std::move(text));
      if (text.empty()) {
        continue;
      }
      if (parsed.summary.title == "未命名会话") {
        parsed.summary.title = one_line_title(text);
      }
      ChatMessage message;
      message.role = ChatRole::User;
      message.kind = "text";
      message.text = std::move(text);
      parsed.messages.push_back(std::move(message));
    } else if (type == "assistant/message") {
      const auto message_found = data.find("message");
      if (message_found == data.end() || !message_found->is_object()) {
        continue;
      }
      const std::string text =
          text_from_blocks(message_found->value("content", nlohmann::json::array()));
      if (text.empty()) {
        continue;
      }
      ChatMessage message;
      message.role = ChatRole::Assistant;
      message.kind = "text";
      message.text = text;
      parsed.messages.push_back(std::move(message));
    } else if (type == "tool/call") {
      ChatMessage message;
      message.role = ChatRole::Tool;
      message.kind = "tool";
      message.call_id = string_field(data, "callId");
      message.tool = string_field(data, "name");
      message.input = string_field(data, "arguments");
      if (message.input.empty()) {
        message.input = "{}";
      }
      message.status = "running";
      if (!message.call_id.empty()) {
        calls[message.call_id] = parsed.messages.size();
      }
      parsed.messages.push_back(std::move(message));
    } else if (type == "tool/result") {
      const auto result_message = data.find("message");
      if (result_message == data.end() || !result_message->is_object()) {
        continue;
      }
      const std::string call_id = string_field(*result_message, "toolCallId");
      const bool is_error = result_message->value("isError", false);
      const std::string text =
          text_from_blocks(result_message->value("content", nlohmann::json::array()));
      std::string error;
      const auto error_found = data.find("error");
      if (error_found != data.end() && error_found->is_object()) {
        error = string_field(*error_found, "name");
        const std::string code = string_field(*error_found, "code");
        const std::string reason = string_field(*error_found, "reason");
        if (!code.empty()) {
          error += (error.empty() ? "" : " / ") + code;
        }
        if (!reason.empty()) {
          error += (error.empty() ? "" : ": ") + reason;
        }
      }
      const auto found = calls.find(call_id);
      if (found != calls.end() && found->second < parsed.messages.size()) {
        ChatMessage& target = parsed.messages[found->second];
        target.status = is_error ? "error" : "completed";
        target.result = text;
        target.error = error;
      } else {
        ChatMessage message;
        message.role = ChatRole::Tool;
        message.kind = "tool";
        message.call_id = call_id;
        message.status = is_error ? "error" : "completed";
        message.result = text;
        message.error = error;
        if (!call_id.empty()) {
          calls[call_id] = parsed.messages.size();
        }
        parsed.messages.push_back(std::move(message));
      }
    }
  }
  if (!header_seen || parsed.summary.id.empty()) {
    return ParsedSession{};
  }
  parsed.summary.message_count = parsed.messages.size();
  return parsed;
}

std::vector<ParsedSession> scan_sessions(const Paths& paths) {
  std::vector<ParsedSession> sessions;
  std::error_code ec;
  const std::filesystem::path root = paths.sessions_dir();
  if (!std::filesystem::is_directory(root, ec)) {
    return sessions;
  }
  std::map<std::string, ParsedSession> newest_by_id;
  for (std::filesystem::recursive_directory_iterator iterator(
           root, std::filesystem::directory_options::skip_permission_denied, ec),
       end;
       iterator != end; iterator.increment(ec)) {
    if (ec) {
      break;
    }
    if (!iterator->is_regular_file(ec)) {
      continue;
    }
    const std::filesystem::path& path = iterator->path();
    const std::string filename = path.filename().string();
    if (filename.rfind("session", 0) != 0 || path.extension() != ".jsonl") {
      continue;
    }
    ParsedSession parsed = parse_session_file(path);
    if (parsed.summary.id.empty()) {
      continue;
    }
    const auto found = newest_by_id.find(parsed.summary.id);
    if (found == newest_by_id.end() ||
        parsed.summary.updated_at_ms >= found->second.summary.updated_at_ms) {
      newest_by_id[parsed.summary.id] = std::move(parsed);
    }
  }
  sessions.reserve(newest_by_id.size());
  for (auto& [id, session] : newest_by_id) {
    (void)id;
    sessions.push_back(std::move(session));
  }
  std::sort(sessions.begin(), sessions.end(), [](const ParsedSession& left,
                                                 const ParsedSession& right) {
    if (left.summary.updated_at_ms != right.summary.updated_at_ms) {
      return left.summary.updated_at_ms > right.summary.updated_at_ms;
    }
    return left.summary.id < right.summary.id;
  });
  return sessions;
}

}  // namespace

std::vector<SessionSummary> list_sessions(const Paths& paths, std::size_t limit) {
  std::vector<SessionSummary> result;
  for (ParsedSession& session : scan_sessions(paths)) {
    if (result.size() >= limit) {
      break;
    }
    result.push_back(std::move(session.summary));
  }
  return result;
}

SessionLoadResult load_session(const Paths& paths, std::string_view id) {
  SessionLoadResult result;
  for (ParsedSession& session : scan_sessions(paths)) {
    if (session.summary.id != id) {
      continue;
    }
    result.id = session.summary.id;
    result.messages = std::move(session.messages);
    return result;
  }
  result.ok = false;
  result.error = "找不到该会话，可能已被移动或不是 JSONL 格式";
  return result;
}

}  // namespace ft::ai
