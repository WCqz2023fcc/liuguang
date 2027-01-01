#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "ai/ai_paths.h"

namespace ft::ai {

// One operation recorded in the local device history. A record can represent a
// successful or failed backup/flash/erase/reboot/restore/verify attempt from
// the AI tool bridge or the regular GUI operation pages.
struct DeviceBookRecord {
  std::string id;
  std::string time;  // ISO-8601 UTC
  std::string serial;
  std::string model;
  std::string codename;
  std::string build;
  std::string slot;
  std::string action;  // backup / flash / erase / reboot / restore / verify / ...
  nlohmann::json parameters = nlohmann::json::object();
  std::string result;  // success / failed / cancelled / demo
  std::string error;
  std::string file;
  std::string sha256;
  std::string note;
};

struct DeviceBookResult {
  bool ok = true;
  std::string error;
  std::string id;
};

struct DeviceBookImportResult {
  bool ok = true;
  std::string error;
  int imported = 0;
  int skipped = 0;
};

[[nodiscard]] nlohmann::json device_book_record_to_json(const DeviceBookRecord& record);
[[nodiscard]] std::optional<DeviceBookRecord> device_book_record_from_json(
    const nlohmann::json& value, std::string* error = nullptr);

// Appends one JSONL record, creating the data directory if needed. Missing
// record time/id are filled in; malformed required fields are rejected.
[[nodiscard]] DeviceBookResult append_device_record(const Paths& paths,
                                                    DeviceBookRecord record);

// Reads all valid records. A missing file is an empty history. Malformed lines
// are skipped and reported through `error` while still returning valid lines.
[[nodiscard]] std::vector<DeviceBookRecord> load_device_records(
    const Paths& paths, std::string* error = nullptr);

// Exports `{version, kind, exported_at, records}` as readable JSON. When
// `serial_filter` is non-empty only records for that device are exported.
[[nodiscard]] DeviceBookResult export_device_book(
    const Paths& paths, const std::filesystem::path& destination,
    std::string_view serial_filter = {});

// Imports records from an export (or a bare record array), deduplicating by
// record id. Imported records are appended to the local JSONL history.
[[nodiscard]] DeviceBookImportResult import_device_book(
    const Paths& paths, const std::filesystem::path& source);

// Plain-text card for sharing. Serial numbers are always masked here.
[[nodiscard]] std::string device_book_share_card(const DeviceBookRecord& record);

}  // namespace ft::ai
