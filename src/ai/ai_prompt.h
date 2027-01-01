#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ft::ai {

// Snapshot injected into every request and returned by the read-only device
// tool. Empty strings mean "unknown"; the connected flag still describes
// whether Liuguang has a selected device.
struct DeviceSnapshot {
  bool connected = false;
  std::string serial;
  std::string model;
  std::string codename;
  std::string android_version;
  std::string build;
  std::string ab_slot;
  std::string unlocked;
  std::string mode;
  std::string state;
  // ISO-8601 timestamp of when this snapshot was collected. The injected
  // context is explicitly a snapshot; current mode/state/slot questions must
  // be re-read with liuguang_device_state.
  std::string captured_at;
};

struct Attachment {
  std::string name;
  std::string path;
  std::uintmax_t size = 0;
  bool directory = false;
};

[[nodiscard]] std::string device_snapshot_json(const DeviceSnapshot& snapshot);
[[nodiscard]] std::string format_device_context(const DeviceSnapshot& snapshot);
[[nodiscard]] std::string compose_task_prompt(const DeviceSnapshot& snapshot,
                                              std::string_view user_text,
                                              const std::vector<Attachment>& attachments = {});

}  // namespace ft::ai
