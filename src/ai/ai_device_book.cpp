#include "ai/ai_device_book.h"

#include <algorithm>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <system_error>

#include "ai/ai_redaction.h"
#include "ai/ai_util.h"

namespace ft::ai {
namespace {

std::string string_field(const nlohmann::json& object, const char* key) {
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

std::string make_record_id() {
  std::random_device device;
  const std::uint64_t random =
      (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device());
  return "dev-" + compact_utc_timestamp() + "-" + std::to_string(random);
}

bool write_text_file(const std::filesystem::path& path, std::string_view content,
                     std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    *error = "无法创建目录 " + path.parent_path().string() + "：" + ec.message();
    return false;
  }
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream) {
    *error = "无法写入 " + path.string();
    return false;
  }
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
  if (!stream) {
    *error = "写入失败 " + path.string();
    return false;
  }
  return true;
}

std::string read_text_file(const std::filesystem::path& path, bool* ok,
                           std::string* error) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    if (std::filesystem::exists(path)) {
      *ok = false;
      *error = "无法读取 " + path.string();
    }
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

std::string action_label(const std::string& action) {
  if (action == "backup") {
    return "备份";
  }
  if (action == "flash") {
    return "刷入";
  }
  if (action == "erase") {
    return "擦除";
  }
  if (action == "reboot" || action == "fastboot") {
    return "重启";
  }
  if (action == "restore") {
    return "恢复";
  }
  if (action == "verify") {
    return "校验";
  }
  return action;
}

std::string result_label(const std::string& result) {
  if (result == "success") {
    return "成功";
  }
  if (result == "failed") {
    return "失败";
  }
  if (result == "cancelled") {
    return "已取消";
  }
  if (result == "demo") {
    return "演示";
  }
  return result.empty() ? "未知" : result;
}

std::string file_name_of(const std::string& path) {
  if (path.empty()) {
    return {};
  }
  std::filesystem::path file(path);
  std::string name = file.filename().string();
  return name.empty() ? path : name;
}

std::string parameter_text(const nlohmann::json& parameters) {
  if (!parameters.is_object() || parameters.empty()) {
    return {};
  }
  std::string text;
  for (auto iterator = parameters.begin(); iterator != parameters.end(); ++iterator) {
    if (!text.empty()) {
      text += "，";
    }
    text += iterator.key();
    text += "=";
    if (iterator.value().is_string()) {
      text += iterator.value().get<std::string>();
    } else {
      text += iterator.value().dump();
    }
  }
  return text;
}

}  // namespace

nlohmann::json device_book_record_to_json(const DeviceBookRecord& record) {
  nlohmann::json document = nlohmann::json::object();
  document["version"] = 1;
  document["id"] = record.id;
  document["time"] = record.time;
  document["serial"] = record.serial;
  document["model"] = record.model;
  document["codename"] = record.codename;
  document["build"] = record.build;
  document["slot"] = record.slot;
  document["action"] = record.action;
  document["parameters"] = record.parameters.is_object() ? record.parameters
                                                         : nlohmann::json::object();
  document["result"] = record.result;
  document["error"] = record.error;
  document["file"] = record.file;
  document["sha256"] = record.sha256;
  document["note"] = record.note;
  return document;
}

std::optional<DeviceBookRecord> device_book_record_from_json(const nlohmann::json& value,
                                                             std::string* error) {
  if (!value.is_object()) {
    if (error != nullptr) {
      *error = "病历记录不是 JSON 对象";
    }
    return std::nullopt;
  }
  DeviceBookRecord record;
  record.id = string_field(value, "id");
  record.time = string_field(value, "time");
  record.serial = string_field(value, "serial");
  record.model = string_field(value, "model");
  record.codename = string_field(value, "codename");
  record.build = string_field(value, "build");
  record.slot = string_field(value, "slot");
  record.action = string_field(value, "action");
  const auto parameters = value.find("parameters");
  if (parameters != value.end() && parameters->is_object()) {
    record.parameters = *parameters;
  }
  record.result = string_field(value, "result");
  record.error = string_field(value, "error");
  record.file = string_field(value, "file");
  record.sha256 = string_field(value, "sha256");
  record.note = string_field(value, "note");
  if (record.serial.empty() || record.action.empty()) {
    if (error != nullptr) {
      *error = "病历记录缺少 serial 或 action";
    }
    return std::nullopt;
  }
  if (record.time.empty()) {
    record.time = utc_now_iso8601();
  }
  if (record.result.empty()) {
    record.result = "success";
  }
  if (record.id.empty()) {
    record.id = make_record_id();
  }
  return record;
}

DeviceBookResult append_device_record(const Paths& paths, DeviceBookRecord record) {
  DeviceBookResult result;
  if (record.serial.empty() || record.action.empty()) {
    result.ok = false;
    result.error = "病历记录缺少设备序列号或动作";
    return result;
  }
  if (record.time.empty()) {
    record.time = utc_now_iso8601();
  }
  if (record.result.empty()) {
    record.result = "success";
  }
  if (record.id.empty()) {
    record.id = make_record_id();
  }
  const std::filesystem::path file = paths.device_book_file();
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建病历本目录：" + ec.message();
    return result;
  }
  std::ofstream stream(file, std::ios::binary | std::ios::app);
  if (!stream) {
    result.ok = false;
    result.error = "无法写入病历本 " + file.string();
    return result;
  }
  const std::string line = device_book_record_to_json(record).dump() + "\n";
  stream.write(line.data(), static_cast<std::streamsize>(line.size()));
  if (!stream) {
    result.ok = false;
    result.error = "写入病历本失败";
    return result;
  }
  result.id = record.id;
  return result;
}

std::vector<DeviceBookRecord> load_device_records(const Paths& paths, std::string* error) {
  std::vector<DeviceBookRecord> records;
  const std::filesystem::path file = paths.device_book_file();
  if (!std::filesystem::exists(file)) {
    return records;
  }
  std::ifstream stream(file, std::ios::binary);
  if (!stream) {
    if (error != nullptr) {
      *error = "无法读取病历本 " + file.string();
    }
    return records;
  }
  std::string line;
  std::size_t line_number = 0;
  while (std::getline(stream, line)) {
    ++line_number;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    try {
      const nlohmann::json value = nlohmann::json::parse(line);
      std::string reason;
      if (auto record = device_book_record_from_json(value, &reason); record.has_value()) {
        records.push_back(std::move(*record));
      } else if (error != nullptr) {
        *error = "跳过病历本第 " + std::to_string(line_number) + " 行：" + reason;
      }
    } catch (const std::exception& exception) {
      if (error != nullptr) {
        *error = "跳过病历本第 " + std::to_string(line_number) + " 行：" + exception.what();
      }
    }
  }
  return records;
}

DeviceBookResult export_device_book(const Paths& paths,
                                    const std::filesystem::path& destination,
                                    std::string_view serial_filter) {
  DeviceBookResult result;
  const std::vector<DeviceBookRecord> records = load_device_records(paths);
  nlohmann::json document = nlohmann::json::object();
  document["version"] = 1;
  document["kind"] = "liuguang-device-book";
  document["exported_at"] = utc_now_iso8601();
  document["records"] = nlohmann::json::array();
  for (const DeviceBookRecord& record : records) {
    if (!serial_filter.empty() && record.serial != serial_filter) {
      continue;
    }
    document["records"].push_back(device_book_record_to_json(record));
  }
  if (!write_text_file(destination, document.dump(2) + "\n", &result.error)) {
    result.ok = false;
    return result;
  }
  return result;
}

DeviceBookImportResult import_device_book(const Paths& paths,
                                          const std::filesystem::path& source) {
  DeviceBookImportResult result;
  bool read_ok = true;
  std::string read_error;
  const std::string content = read_text_file(source, &read_ok, &read_error);
  if (!read_ok) {
    result.ok = false;
    result.error = read_error;
    return result;
  }
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(content);
  } catch (const std::exception& exception) {
    result.ok = false;
    result.error = "导入文件不是有效的 JSON：" + std::string(exception.what());
    return result;
  }

  const nlohmann::json* entries = nullptr;
  if (document.is_array()) {
    entries = &document;
  } else if (document.is_object()) {
    const auto records = document.find("records");
    if (records == document.end() || !records->is_array()) {
      result.ok = false;
      result.error = "导入文件缺少 records 数组";
      return result;
    }
    entries = &*records;
  } else {
    result.ok = false;
    result.error = "导入文件格式无效";
    return result;
  }

  std::set<std::string> existing_ids;
  for (const DeviceBookRecord& record : load_device_records(paths)) {
    existing_ids.insert(record.id);
  }
  for (const nlohmann::json& item : *entries) {
    std::string reason;
    auto record = device_book_record_from_json(item, &reason);
    if (!record.has_value()) {
      ++result.skipped;
      if (!result.error.empty()) {
        result.error += "；";
      }
      result.error += "跳过一条记录：" + reason;
      continue;
    }
    if (existing_ids.count(record->id) != 0) {
      ++result.skipped;
      continue;
    }
    const DeviceBookResult appended = append_device_record(paths, *record);
    if (!appended.ok) {
      result.ok = false;
      result.error = appended.error;
      return result;
    }
    existing_ids.insert(record->id);
    ++result.imported;
  }
  return result;
}

std::string device_book_share_card(const DeviceBookRecord& record) {
  std::ostringstream out;
  out << "流光设备档案\n";
  std::string device = record.model;
  if (!record.codename.empty()) {
    device += device.empty() ? record.codename : "（" + record.codename + "）";
  }
  if (!device.empty()) {
    out << "设备：" << device << "\n";
  }
  out << "序列号：" << mask_serial(record.serial) << "\n";
  if (!record.build.empty()) {
    out << "构建：" << record.build;
    if (!record.slot.empty()) {
      out << " · 槽位 " << record.slot;
    }
    out << "\n";
  }
  out << "时间：" << record.time << "\n";
  out << "操作：" << action_label(record.action) << "（" << result_label(record.result)
      << "）\n";
  const std::string params = parameter_text(record.parameters);
  if (!params.empty()) {
    out << "参数：" << params << "\n";
  }
  if (!record.file.empty()) {
    out << "文件：" << file_name_of(record.file) << "\n";
  }
  if (!record.sha256.empty()) {
    out << "SHA-256：" << record.sha256 << "\n";
  }
  if (!record.error.empty()) {
    out << "原因：" << record.error << "\n";
  }
  if (!record.note.empty()) {
    out << "备注：" << record.note << "\n";
  }
  out << "（序列号已打码）";
  return out.str();
}

}  // namespace ft::ai
