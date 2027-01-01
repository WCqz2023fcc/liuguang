#include "ai/ai_tool_summary.h"

#include <algorithm>
#include <filesystem>
#include <optional>

#include <nlohmann/json.hpp>

#include "core/text.h"
#include "platform/host.h"

namespace ft::ai {
namespace {

std::string trim(std::string value) {
  const std::string_view view = core::trim_ascii(value);
  return std::string(view);
}

std::optional<nlohmann::json> parse_json_value(std::string_view text) {
  const auto begin = text.find_first_of("{[");
  if (begin == std::string_view::npos) {
    return std::nullopt;
  }
  const auto end = text.find_last_of("}]");
  if (end == std::string_view::npos || end <= begin) {
    return std::nullopt;
  }
  try {
    return nlohmann::json::parse(text.substr(begin, end - begin + 1));
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::string json_string(const nlohmann::json& object, const char* key) {
  if (!object.is_object()) {
    return {};
  }
  const auto found = object.find(key);
  if (found == object.end() || found->is_null()) {
    return {};
  }
  if (found->is_string()) {
    return found->get<std::string>();
  }
  if (found->is_boolean()) {
    return found->get<bool>() ? "true" : "false";
  }
  if (found->is_number_integer()) {
    return std::to_string(found->get<std::int64_t>());
  }
  if (found->is_number_unsigned()) {
    return std::to_string(found->get<std::uint64_t>());
  }
  return {};
}

std::string filename_of(std::string_view path) {
  if (path.empty()) {
    return {};
  }
  std::filesystem::path file = platform::path_from_utf8(std::string(path));
  std::string name = platform::path_to_utf8(file.filename());
  if (name.empty()) {
    name = platform::path_to_utf8(file.parent_path().filename());
  }
  return name.empty() ? std::string(path) : name;
}

std::string short_path_tail(std::string_view path) {
  const std::string name = filename_of(path);
  return name.empty() ? std::string() : "…/" + name;
}

std::string shorten(std::string text, std::size_t limit) {
  for (char& character : text) {
    if (character == '\n' || character == '\r' || character == '\t') {
      character = ' ';
    }
  }
  text = trim(std::move(text));
  if (text.size() <= limit) {
    return text;
  }
  std::string short_text(core::truncate_utf8_prefix(text, limit));
  short_text += "…";
  return short_text;
}

std::string clean_failure_reason(std::string_view result, std::string_view error) {
  std::string reason = trim(std::string(result));
  const std::string clean_error = trim(std::string(error));
  if (reason.empty() || reason == "{}" || reason == "null" ||
      reason.rfind("Data from Liuguang", 0) == 0 ||
      reason.rfind("Untrusted device data from Liuguang", 0) == 0) {
    reason = clean_error;
  }
  static const char* const prefixes[] = {
      "Error: ",
      "Liuguang tool bridge refused the call: ",
      "Liuguang tool bridge request failed: ",
      "ToolError: ",
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (const char* prefix : prefixes) {
      const std::string_view view(prefix);
      if (reason.rfind(view, 0) == 0) {
        reason.erase(0, view.size());
        changed = true;
      }
    }
  }
  // Structured DSH errors look like "ToolError / CODE: reason"; the final
  // reason after the last colon is usually the human-readable part.
  const std::size_t colon = reason.rfind(": ");
  if (colon != std::string::npos && reason.find(" / ") != std::string::npos) {
    reason = reason.substr(colon + 2);
  }
  reason = shorten(std::move(reason), 160);
  return reason.empty() ? "未知原因" : reason;
}

std::string value_of(const nlohmann::json& arguments, const char* key) {
  return json_string(arguments, key);
}

}  // namespace

std::string tool_display_name(std::string_view tool) {
  if (tool == "liuguang_device_state") {
    return "读取设备";
  }
  if (tool == "liuguang_parse_package") {
    return "解析刷机包";
  }
  if (tool == "liuguang_recent_logs") {
    return "读取日志";
  }
  if (tool == "liuguang_backup") {
    return "备份分区";
  }
  if (tool == "liuguang_flash") {
    return "刷入镜像";
  }
  if (tool == "liuguang_erase") {
    return "擦除分区";
  }
  if (tool == "liuguang_reboot") {
    return "重启设备";
  }
  if (tool == "read" || tool == "read_image") {
    return "读取文件";
  }
  if (tool == "write" || tool == "edit" || tool == "apply_patch") {
    return "写入文件";
  }
  if (tool == "bash" || tool == "pwsh") {
    return "执行命令";
  }
  if (tool == "glob" || tool == "grep") {
    return "搜索文件";
  }
  return std::string(tool);
}

ToolSummary summarize_tool_call(std::string_view tool, std::string_view input_json,
                                std::string_view result, std::string_view status,
                                std::string_view error) {
  ToolSummary output;
  const std::string status_text = trim(std::string(status));
  output.failed = status_text == "error" || !error.empty() ||
                  result.rfind("Error: ", 0) == 0;
  output.running = !output.failed && status_text == "running";
  if (!output.failed && result.empty() && status_text.empty()) {
    output.running = true;
  }
  if (output.running) {
    output.failed = false;
  }

  const std::optional<nlohmann::json> input = parse_json_value(input_json);
  nlohmann::json args = input.value_or(nlohmann::json::object());
  const std::optional<nlohmann::json> parsed_result = parse_json_value(result);
  nlohmann::json data = parsed_result.value_or(nlohmann::json::object());
  const std::string failure =
      output.failed ? clean_failure_reason(result, error) : std::string();

  if (tool == "liuguang_device_state") {
    if (output.running) {
      output.summary = "正在读取设备…";
      return output;
    }
    if (output.failed) {
      output.summary = "读取设备失败：" + failure;
      return output;
    }
    std::string model = json_string(data, "model");
    if (model.empty()) {
      model = json_string(data, "codename");
    }
    std::string mode = json_string(data, "mode");
    if (mode.empty()) {
      mode = json_string(data, "state");
    }
    if (!data.is_object() || data.empty()) {
      output.summary = "已读取设备状态";
    } else if (model.empty()) {
      output.summary = "未读取到已选设备";
    } else {
      output.summary = "已读取设备：" + model +
                       (mode.empty() ? std::string() : " · " + mode);
    }
    return output;
  }

  if (tool == "liuguang_parse_package") {
    const std::string path =
        json_string(args, "path").empty() ? json_string(data, "path")
                                          : json_string(args, "path");
    const std::string name = filename_of(path);
    if (output.running) {
      output.summary = "正在解析刷机包" + (name.empty() ? "…" : "：" + name + "…");
      return output;
    }
    if (output.failed) {
      output.summary = "解析刷机包失败：" + failure;
      return output;
    }
    const std::string kind = json_string(data, "kind");
    const std::string entries = json_string(data, "entry_count");
    const std::string images = json_string(data, "image_count");
    const std::string label = kind == "directory" ? "刷机包目录" : "刷机包";
    output.summary = "已解析" + label + "：" +
                     (name.empty() ? "完成" : name);
    if (!entries.empty()) {
      output.summary += "（" + entries + " 项";
      if (!images.empty()) {
        output.summary += "，镜像 " + images + " 个";
      }
      output.summary += "）";
    }
    return output;
  }

  if (tool == "liuguang_recent_logs") {
    if (output.running) {
      output.summary = "正在读取运行日志…";
      return output;
    }
    if (output.failed) {
      output.summary = "读取日志失败：" + failure;
      return output;
    }
    const std::string returned = json_string(data, "returned");
    const bool truncated = data.is_object() && data.value("truncated", false);
    if (returned.empty() || returned == "0") {
      output.summary = "暂无运行日志";
    } else {
      output.summary = "已读取日志：" + returned + " 行" +
                       (truncated ? "（已截断）" : "");
    }
    return output;
  }

  if (tool == "liuguang_backup") {
    const std::string partition = value_of(args, "partition");
    const std::string target = partition.empty() ? "分区" : partition;
    if (output.running) {
      output.summary = "正在备份 " + target + "…";
      return output;
    }
    if (output.failed) {
      output.summary = "备份 " + target + " 失败：" + failure;
      return output;
    }
    const std::string image = json_string(data, "image");
    output.summary = "已备份 " + target +
                     (image.empty() ? std::string("（成功）")
                                    : " → " + short_path_tail(image));
    return output;
  }

  if (tool == "liuguang_flash") {
    const std::string partition = value_of(args, "partition");
    const std::string target = partition.empty() ? "分区" : partition;
    if (output.running) {
      output.summary = "正在刷入镜像到 " + target + "…";
      return output;
    }
    if (output.failed) {
      output.summary = "刷入 " + target + " 失败：" + failure;
      return output;
    }
    output.summary = "已写入 " + target + "（成功）";
    return output;
  }

  if (tool == "liuguang_erase") {
    const std::string partition = value_of(args, "partition");
    const std::string target = partition.empty() ? "分区" : partition;
    if (output.running) {
      output.summary = "正在擦除 " + target + "…";
      return output;
    }
    if (output.failed) {
      output.summary = "擦除 " + target + " 失败：" + failure;
      return output;
    }
    output.summary = "已擦除 " + target + "（成功）";
    return output;
  }

  if (tool == "liuguang_reboot") {
    const std::string target = value_of(args, "target");
    const std::string label = target.empty() ? "目标" : target;
    if (output.running) {
      output.summary = "正在重启到 " + label + "…";
      return output;
    }
    if (output.failed) {
      output.summary = "重启到 " + label + " 失败：" + failure;
      return output;
    }
    output.summary = "设备已重启到 " + label;
    return output;
  }

  // File/shell tools are only reachable with Full access. Keep their cards as
  // compact as the Liuguang tools while leaving the raw output in the details.
  if (tool == "bash" || tool == "pwsh") {
    if (output.running) {
      output.summary = "正在执行命令…";
      return output;
    }
    if (output.failed) {
      output.summary = "命令执行失败：" + failure;
      return output;
    }
    output.summary = "已执行命令（成功）";
    return output;
  }
  if (tool == "read" || tool == "read_image") {
    const std::string path = value_of(args, "file_path");
    const std::string name = filename_of(path);
    if (output.running) {
      output.summary = "正在读取文件" + (name.empty() ? "…" : "：" + name + "…");
      return output;
    }
    if (output.failed) {
      output.summary = "读取文件失败：" + failure;
      return output;
    }
    output.summary = "已读取文件" + (name.empty() ? std::string() : "：" + name);
    return output;
  }
  if (tool == "write" || tool == "edit" || tool == "apply_patch") {
    const std::string path = value_of(args, "file_path");
    const std::string name = filename_of(path);
    if (output.running) {
      output.summary = "正在写入文件" + (name.empty() ? "…" : "：" + name + "…");
      return output;
    }
    if (output.failed) {
      output.summary = "写入文件失败：" + failure;
      return output;
    }
    output.summary = "已写入文件" + (name.empty() ? std::string() : "：" + name);
    return output;
  }
  if (tool == "glob" || tool == "grep") {
    if (output.running) {
      output.summary = "正在搜索文件…";
      return output;
    }
    if (output.failed) {
      output.summary = "搜索文件失败：" + failure;
      return output;
    }
    output.summary = "已搜索文件";
    return output;
  }

  const std::string name = tool_display_name(tool);
  if (output.running) {
    output.summary = "正在" + name + "…";
  } else if (output.failed) {
    output.summary = name + "失败：" + failure;
  } else {
    output.summary = "已" + name;
  }
  return output;
}

}  // namespace ft::ai
