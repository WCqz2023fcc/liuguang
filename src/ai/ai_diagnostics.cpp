#include "ai/ai_diagnostics.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>
#include <vector>

#include "ai/ai_device_book.h"
#include "ai/ai_redaction.h"
#include "ai/ai_util.h"
#include "core/version.h"

namespace ft::ai {
namespace {

constexpr std::size_t kMaxLogTailBytes = 128 * 1024;
constexpr std::size_t kMaxToolLogTailBytes = 256 * 1024;

std::string read_text(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

// Reads at most `max_bytes` from the tail of a file. If the offset lands in
// the middle of a line, that partial first line is dropped.
std::string read_tail(const std::filesystem::path& path, std::size_t max_bytes) {
  std::error_code ec;
  const std::uintmax_t size = std::filesystem::file_size(path, ec);
  if (ec) {
    return {};
  }
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return {};
  }
  if (size > max_bytes) {
    stream.seekg(static_cast<std::streamoff>(size - max_bytes));
  }
  std::string content((std::istreambuf_iterator<char>(stream)),
                      std::istreambuf_iterator<char>());
  if (size > max_bytes) {
    const std::size_t newline = content.find('\n');
    if (newline != std::string::npos) {
      content.erase(0, newline + 1);
    }
  }
  return content;
}

std::vector<std::string> recent_lines(const std::vector<std::string>& lines,
                                      std::size_t limit = 400) {
  const std::size_t first = lines.size() > limit ? lines.size() - limit : 0;
  return std::vector<std::string>(lines.begin() + static_cast<std::ptrdiff_t>(first),
                                  lines.end());
}

std::string join_lines(const std::vector<std::string>& lines) {
  std::string content;
  for (const std::string& line : lines) {
    content += line;
    content += "\n";
  }
  return content;
}

std::uint32_t crc32(const std::string& data) {
  static const std::array<std::uint32_t, 256> table = [] {
    std::array<std::uint32_t, 256> values{};
    for (std::uint32_t index = 0; index < values.size(); ++index) {
      std::uint32_t value = index;
      for (int bit = 0; bit < 8; ++bit) {
        value = (value & 1U) != 0U ? (0xEDB88320U ^ (value >> 1U)) : (value >> 1U);
      }
      values[index] = value;
    }
    return values;
  }();
  std::uint32_t crc = 0xFFFFFFFFU;
  for (const unsigned char byte : data) {
    crc = table[(crc ^ byte) & 0xFFU] ^ (crc >> 8U);
  }
  return crc ^ 0xFFFFFFFFU;
}

void append_u16(std::string& out, std::uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFFU));
  out.push_back(static_cast<char>((value >> 8U) & 0xFFU));
}

void append_u32(std::string& out, std::uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFFU));
  out.push_back(static_cast<char>((value >> 8U) & 0xFFU));
  out.push_back(static_cast<char>((value >> 16U) & 0xFFU));
  out.push_back(static_cast<char>((value >> 24U) & 0xFFU));
}

void dos_time_date(std::uint16_t* time, std::uint16_t* date) {
  const std::time_t now = std::time(nullptr);
  std::tm parts{};
#ifdef _WIN32
  localtime_s(&parts, &now);
#else
  localtime_r(&now, &parts);
#endif
  *time = static_cast<std::uint16_t>(((parts.tm_hour & 0x1F) << 11) |
                                     ((parts.tm_min & 0x3F) << 5) |
                                     ((parts.tm_sec / 2) & 0x1F));
  *date = static_cast<std::uint16_t>((((parts.tm_year + 1900 - 1980) & 0x7F) << 9) |
                                     (((parts.tm_mon + 1) & 0x0F) << 5) |
                                     (parts.tm_mday & 0x1F));
}

std::string build_zip(const std::vector<DiagnosticFile>& files) {
  std::uint16_t time = 0;
  std::uint16_t date = 0;
  dos_time_date(&time, &date);
  struct CentralEntry {
    std::string name;
    std::uint32_t crc = 0;
    std::uint32_t size = 0;
    std::uint32_t offset = 0;
  };
  std::vector<CentralEntry> central;
  std::string output;
  for (const DiagnosticFile& file : files) {
    CentralEntry entry;
    entry.name = file.name;
    entry.crc = crc32(file.content);
    entry.size = static_cast<std::uint32_t>(file.content.size());
    entry.offset = static_cast<std::uint32_t>(output.size());
    append_u32(output, 0x04034B50U);
    append_u16(output, 20);
    append_u16(output, 0x0800U);  // UTF-8 names
    append_u16(output, 0);        // stored
    append_u16(output, time);
    append_u16(output, date);
    append_u32(output, entry.crc);
    append_u32(output, entry.size);
    append_u32(output, entry.size);
    append_u16(output, static_cast<std::uint16_t>(entry.name.size()));
    append_u16(output, 0);
    output += entry.name;
    output += file.content;
    central.push_back(std::move(entry));
  }
  const std::uint32_t central_offset = static_cast<std::uint32_t>(output.size());
  for (const CentralEntry& entry : central) {
    append_u32(output, 0x02014B50U);
    append_u16(output, 20);
    append_u16(output, 20);
    append_u16(output, 0x0800U);
    append_u16(output, 0);
    append_u16(output, time);
    append_u16(output, date);
    append_u32(output, entry.crc);
    append_u32(output, entry.size);
    append_u32(output, entry.size);
    append_u16(output, static_cast<std::uint16_t>(entry.name.size()));
    append_u16(output, 0);
    append_u16(output, 0);
    append_u16(output, 0);
    append_u16(output, 0);
    append_u32(output, 0);
    append_u32(output, entry.offset);
    output += entry.name;
  }
  const std::uint32_t central_size =
      static_cast<std::uint32_t>(output.size()) - central_offset;
  append_u32(output, 0x06054B50U);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, static_cast<std::uint16_t>(central.size()));
  append_u16(output, static_cast<std::uint16_t>(central.size()));
  append_u32(output, central_size);
  append_u32(output, central_offset);
  append_u16(output, 0);
  return output;
}

std::string mask_device_json(nlohmann::json device) {
  if (!device.is_object()) {
    device = nlohmann::json::object();
  }
  if (device.contains("serial") && device["serial"].is_string()) {
    device["serial"] = mask_serial(device["serial"].get<std::string>());
  }
  return device.dump(2);
}

}  // namespace

std::vector<DiagnosticFile> build_diagnostic_files(const Paths& paths,
                                                   const DiagnosticContext& context) {
  std::vector<DeviceBookRecord> records = load_device_records(paths);

  std::vector<std::string> secrets;
  const auto trimmed = [](std::string value) {
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' || value.back() == ' ' ||
            value.back() == '\t')) {
      value.pop_back();
    }
    std::size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == ' ' || value[begin] == '\t')) {
      ++begin;
    }
    return value.substr(begin);
  };
  if (const std::string api_key = trimmed(read_text(paths.api_key_file()));
      !api_key.empty()) {
    secrets.push_back(api_key);
  }
  if (const std::string token = trimmed(read_text(paths.device_token_file()));
      !token.empty()) {
    secrets.push_back(token);
  }
  for (const std::string& secret : context.extra_secrets) {
    if (!secret.empty()) {
      secrets.push_back(secret);
    }
  }
  std::vector<std::string> serials;
  for (const DeviceBookRecord& record : records) {
    if (!record.serial.empty() &&
        std::find(serials.begin(), serials.end(), record.serial) == serials.end()) {
      serials.push_back(record.serial);
    }
  }
  if (context.device.is_object() && context.device.contains("serial") &&
      context.device["serial"].is_string()) {
    const std::string serial = context.device["serial"].get<std::string>();
    if (!serial.empty() && std::find(serials.begin(), serials.end(), serial) == serials.end()) {
      serials.push_back(serial);
    }
  }
  std::vector<std::string_view> secret_views;
  for (const std::string& secret : secrets) {
    secret_views.push_back(secret);
  }
  std::vector<std::string_view> serial_views;
  for (const std::string& serial : serials) {
    serial_views.push_back(serial);
  }
  const auto redact = [&](std::string_view text) {
    return redact_diagnostics_text(text, secret_views, serial_views);
  };

  std::vector<DiagnosticFile> files;
  DiagnosticFile readme;
  readme.name = "README.txt";
  readme.content =
      "流光失败现场诊断包\n"
      "====================\n"
      "本诊断包在本地生成，默认不会上传到任何服务器。\n"
      "生成时间：" + (context.generated_at.empty() ? utc_now_iso8601() : context.generated_at) +
      "\n版本：" + (context.app_version.empty() ? std::string(core::version())
                                               : context.app_version) +
      "\n\n已脱敏：API Key、token、GitHub 信息、cookie、密码和设备序列号。\n"
      "设备档案中的序列号已打码；原始日志只保留最近一段尾部。\n"
      "分享前请再检查是否包含你不想公开的路径或设备信息。\n";
  files.push_back(std::move(readme));

  DiagnosticFile snapshot;
  snapshot.name = "device-snapshot.json";
  snapshot.content = mask_device_json(context.device) + "\n";
  files.push_back(std::move(snapshot));

  DiagnosticFile book;
  book.name = "device-book.jsonl";
  for (const DeviceBookRecord& record : records) {
    nlohmann::json value = device_book_record_to_json(record);
    value["serial"] = mask_serial(record.serial);
    book.content += value.dump() + "\n";
  }
  files.push_back(std::move(book));

  DiagnosticFile packages;
  packages.name = "packages.json";
  packages.content = redact(context.packages.dump(2)) + "\n";
  files.push_back(std::move(packages));

  DiagnosticFile failure;
  failure.name = "failure.txt";
  failure.content = "触发原因：" + redact(context.trigger) +
                    "\n失败工具：" + redact(context.failing_tool) +
                    "\n失败命令：" + redact(context.failing_command) +
                    "\n错误信息：" + redact(context.error) + "\n";
  files.push_back(std::move(failure));

  DiagnosticFile run_log;
  run_log.name = "recent-logs.txt";
  run_log.content = redact(join_lines(recent_lines(context.recent_log_lines)));
  files.push_back(std::move(run_log));

  DiagnosticFile ai_log;
  ai_log.name = "ai-log-tail.txt";
  ai_log.content = redact(read_tail(paths.ai_log_file(), kMaxLogTailBytes));
  files.push_back(std::move(ai_log));

  DiagnosticFile tool_log;
  tool_log.name = "tool-calls-tail.jsonl";
  tool_log.content = redact(read_tail(paths.tool_log_file(), kMaxToolLogTailBytes));
  files.push_back(std::move(tool_log));

  const std::string generated_at =
      context.generated_at.empty() ? utc_now_iso8601() : context.generated_at;
  nlohmann::json report = nlohmann::json::object();
  report["kind"] = "liuguang-diagnostics";
  report["version"] = 1;
  report["generated_at"] = generated_at;
  report["app_version"] =
      context.app_version.empty() ? std::string(core::version()) : context.app_version;
  report["trigger"] = redact(context.trigger);
  report["failing_tool"] = redact(context.failing_tool);
  report["failing_command"] = redact(context.failing_command);
  report["error"] = redact(context.error);
  report["redacted"] = true;
  report["redaction_note"] =
      "已脱敏：API Key、token、GitHub 信息、cookie、密码和设备序列号";
  nlohmann::json masked_device = context.device;
  if (!masked_device.is_object()) {
    masked_device = nlohmann::json::object();
  }
  if (masked_device.contains("serial") && masked_device["serial"].is_string()) {
    masked_device["serial"] = mask_serial(masked_device["serial"].get<std::string>());
  }
  report["device"] = masked_device;
  report["device_book_record_count"] = records.size();
  report["packages"] = context.packages;
  report["files"] = nlohmann::json::array();
  for (const DiagnosticFile& file : files) {
    report["files"].push_back(file.name);
  }
  report["files"].push_back("report.json");
  DiagnosticFile report_file;
  report_file.name = "report.json";
  report_file.content = redact(report.dump(2)) + "\n";
  files.push_back(std::move(report_file));
  return files;
}

DiagnosticsResult create_diagnostics_zip(const Paths& paths,
                                         const DiagnosticContext& context) {
  DiagnosticsResult result;
  const std::vector<DiagnosticFile> files = build_diagnostic_files(paths, context);
  const std::string zip = build_zip(files);
  std::error_code ec;
  std::filesystem::create_directories(paths.diagnostics_dir(), ec);
  if (ec) {
    result.error = "无法创建诊断目录：" + ec.message();
    return result;
  }
  const std::string stamp = compact_utc_timestamp();
  std::filesystem::path target =
      paths.diagnostics_dir() / ("liuguang-diagnostics-" + stamp + ".zip");
  for (int suffix = 1; std::filesystem::exists(target, ec); ++suffix) {
    target = paths.diagnostics_dir() /
             ("liuguang-diagnostics-" + stamp + "-" + std::to_string(suffix) + ".zip");
  }
  std::ofstream stream(target, std::ios::binary | std::ios::trunc);
  if (!stream) {
    result.error = "无法写入诊断包 " + target.string();
    return result;
  }
  stream.write(zip.data(), static_cast<std::streamsize>(zip.size()));
  if (!stream) {
    result.error = "写入诊断包失败";
    return result;
  }
  result.ok = true;
  result.zip_path = target;
  result.report = files.back().content;
  result.files.clear();
  for (const DiagnosticFile& file : files) {
    result.files.push_back(file.name);
  }
  return result;
}

}  // namespace ft::ai
