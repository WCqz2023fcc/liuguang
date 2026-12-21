#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "core/result.h"

namespace ft::domain {

struct DisplayResolution {
  int width = 0;
  int height = 0;
};

// Normalized device information for the ADB `device` state. Fields are empty
// when the corresponding shell output has no usable source on this device.
struct DeviceInfo {
  std::string brand;
  std::string android_version;
  std::string cpu_model;
  std::string cpu_arch;
  std::optional<DisplayResolution> resolution;
  std::optional<bool> unlocked;
  std::string current_slot;
  std::string kernel_version;
  std::string model;
  std::string codename;
  std::string build;
  std::string build_date;
  std::string selinux;
  std::string bootloader;
};

using DeviceProperties = std::map<std::string, std::string>;

// Parse `adb shell getprop` output. Only complete single-line
// `[key]: [value]` entries are retained; continuation lines of multi-line
// properties are ignored because the detail fields only consume single-line
// properties.
core::Result<DeviceProperties> parse_getprop(std::string_view output);

// Parse `adb shell wm size` output. An `Override size:` entry wins over the
// physical size because it is the currently active logical resolution.
core::Result<DisplayResolution> parse_wm_size(std::string_view output);

// Build normalized fields from parsed getprop values plus optional outputs of
// `wm size`, `uname -r`, and `getenforce`. Missing sources are left empty so
// the UI can show an explicit unavailable value instead of failing the whole
// details panel.
DeviceInfo build_device_info(const DeviceProperties& properties,
                             const std::optional<DisplayResolution>& resolution,
                             std::string_view kernel_release,
                             std::string_view selinux_state);

}  // namespace ft::domain
