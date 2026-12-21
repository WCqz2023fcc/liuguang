#include "domain/device_info.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/text.h"

namespace ft::domain {
namespace {

core::Error parse_error(std::string message, std::string_view output) {
  std::vector<std::string> context;
  const std::string tail = core::tail_output(output);
  if (!tail.empty()) {
    context.emplace_back("output:\n" + tail);
  }
  return core::Error{core::ErrorCode::ParseError, std::move(message),
                     "check the adb shell output format on this device",
                     std::move(context)};
}

std::optional<int> parse_int(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

std::string trimmed(std::string_view value) {
  return std::string(core::trim_ascii(value));
}

std::string lowered(std::string_view value) {
  std::string out(value);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

std::string property(const DeviceProperties& properties, const char* key) {
  const auto found = properties.find(key);
  if (found == properties.end()) {
    return {};
  }
  return trimmed(found->second);
}

std::string first_property(const DeviceProperties& properties,
                           std::initializer_list<const char*> keys) {
  for (const char* key : keys) {
    std::string value = property(properties, key);
    if (!value.empty()) {
      return value;
    }
  }
  return {};
}

std::optional<bool> unlocked_from_properties(const DeviceProperties& properties) {
  const std::string flash_locked = lowered(property(properties, "ro.boot.flash.locked"));
  if (flash_locked == "0") {
    return true;
  }
  if (flash_locked == "1") {
    return false;
  }

  const std::string lock_state =
      lowered(property(properties, "ro.secureboot.lockstate"));
  if (lock_state == "unlocked") {
    return true;
  }
  if (lock_state == "locked") {
    return false;
  }

  const std::string vbmeta =
      lowered(property(properties, "ro.boot.vbmeta.device_state"));
  if (vbmeta == "unlocked") {
    return true;
  }
  if (vbmeta == "locked") {
    return false;
  }

  const std::string verified =
      lowered(property(properties, "ro.boot.verifiedbootstate"));
  if (verified == "orange") {
    return true;
  }
  if (verified == "green" || verified == "yellow") {
    return false;
  }
  return std::nullopt;
}

std::string slot_from_properties(const DeviceProperties& properties) {
  std::string slot = property(properties, "ro.boot.slot_suffix");
  while (!slot.empty() && (slot.front() == '_' || slot.front() == '-')) {
    slot.erase(slot.begin());
  }
  if (slot.empty()) {
    slot = property(properties, "ro.boot.slot");
  }
  return slot;
}

std::string padded2(int value) {
  return value < 10 ? "0" + std::to_string(value) : std::to_string(value);
}

bool is_time_component(std::string_view text, int* value) {
  if (text.size() != 2U) {
    return false;
  }
  const auto parsed = parse_int(text);
  if (!parsed.has_value()) {
    return false;
  }
  *value = *parsed;
  return true;
}

bool parse_time(std::string_view text, int* hour, int* minute, int* second) {
  if (text.size() != 8U || text[2] != ':' || text[5] != ':') {
    return false;
  }
  if (!is_time_component(text.substr(0, 2), hour) ||
      !is_time_component(text.substr(3, 2), minute) ||
      !is_time_component(text.substr(6, 2), second)) {
    return false;
  }
  return *hour >= 0 && *hour <= 23 && *minute >= 0 && *minute <= 59 &&
         *second >= 0 && *second <= 59;
}

// Android exposes ro.build.date as a ctime-like value such as
// "Wed Oct 29 11:14:48 UTC 2025". Return a compact display form; unknown
// formats are passed through so a nonstandard build still shows its date.
std::string format_build_date(std::string_view raw) {
  const std::string value = trimmed(raw);
  if (value.empty()) {
    return {};
  }
  const auto tokens = core::split_whitespace(value);
  if (tokens.size() != 5U && tokens.size() != 6U) {
    return value;
  }

  const std::string month = lowered(tokens[1]);
  static constexpr const char* kMonths[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                            "jul", "aug", "sep", "oct", "nov", "dec"};
  int month_number = 0;
  for (int index = 0; index < 12; ++index) {
    if (month == kMonths[index]) {
      month_number = index + 1;
      break;
    }
  }
  const std::optional<int> day = parse_int(tokens[2]);
  int hour = 0;
  int minute = 0;
  int second = 0;
  int year = 0;
  if (month_number == 0 || !day.has_value() || *day < 1 || *day > 31 ||
      !parse_time(tokens[3], &hour, &minute, &second)) {
    return value;
  }
  const auto parsed_year = parse_int(tokens.back());
  if (!parsed_year.has_value() || *parsed_year < 1970 || *parsed_year > 9999) {
    return value;
  }
  year = *parsed_year;

  std::string formatted = std::to_string(year) + "-" + padded2(month_number) + "-" +
                          padded2(*day) + " " + padded2(hour) + ":" + padded2(minute) +
                          ":" + padded2(second);
  if (tokens.size() == 6U) {
    formatted += " " + tokens[4];
  }
  return formatted;
}

std::string value_after_prefix(std::string_view line, std::string_view prefix,
                               bool* matched) {
  *matched = line.starts_with(prefix);
  if (!*matched) {
    return {};
  }
  return trimmed(line.substr(prefix.size()));
}

}  // namespace

core::Result<DeviceProperties> parse_getprop(std::string_view output) {
  DeviceProperties properties;
  for (const std::string& line : core::split_text_lines(output)) {
    if (line.size() < 6U || line.front() != '[' || line.back() != ']') {
      continue;
    }
    const std::size_t separator = line.find("]: [");
    if (separator == std::string::npos || separator == 0U) {
      continue;
    }
    const std::size_t value_start = separator + 4U;
    if (value_start >= line.size()) {
      continue;
    }
    const std::string key = line.substr(1U, separator - 1U);
    if (key.empty()) {
      continue;
    }
    // `line.back()` is the value's closing bracket. Continuation lines of
    // multi-line properties are ignored before reaching this point.
    properties[key] = line.substr(value_start, line.size() - value_start - 1U);
  }
  if (properties.empty()) {
    return parse_error("getprop: no [key]: [value] properties found", output);
  }
  return properties;
}

core::Result<DisplayResolution> parse_wm_size(std::string_view output) {
  std::optional<DisplayResolution> physical;
  std::optional<DisplayResolution> override_size;
  for (const std::string& line : core::split_text_lines(output)) {
    const std::string value = trimmed(line);
    bool matched = false;
    std::string size_text = value_after_prefix(value, "Physical size:", &matched);
    if (!matched) {
      size_text = value_after_prefix(value, "Override size:", &matched);
    }
    if (!matched) {
      continue;
    }
    if (size_text.empty()) {
      return parse_error("wm size: empty size value", output);
    }
    const std::size_t separator = size_text.find_first_of("xX");
    if (separator == std::string::npos) {
      return parse_error("wm size: expected WIDTHxHEIGHT", output);
    }
    const std::optional<int> width = parse_int(size_text.substr(0, separator));
    const std::optional<int> height = parse_int(size_text.substr(separator + 1U));
    if (!width.has_value() || !height.has_value() || *width <= 0 || *height <= 0) {
      return parse_error("wm size: invalid display dimensions", output);
    }
    const DisplayResolution parsed{*width, *height};
    if (value.starts_with("Physical size:")) {
      physical = parsed;
    } else {
      override_size = parsed;
    }
  }
  if (override_size.has_value()) {
    return *override_size;
  }
  if (physical.has_value()) {
    return *physical;
  }
  return parse_error("wm size: no Physical size or Override size row found", output);
}

DeviceInfo build_device_info(const DeviceProperties& properties,
                             const std::optional<DisplayResolution>& resolution,
                             std::string_view kernel_release,
                             std::string_view selinux_state) {
  DeviceInfo info;
  info.brand =
      first_property(properties, {"ro.product.brand", "ro.product.manufacturer"});
  info.android_version =
      first_property(properties, {"ro.build.version.release",
                                  "ro.build.version.release_or_preview_display"});
  // ro.soc.model is the SoC model identifier (for alioth: SM8250). Android
  // does not expose a marketing name such as "Snapdragon 870" in getprop.
  info.cpu_model =
      first_property(properties, {"ro.soc.model", "ro.board.platform", "ro.hardware"});
  info.cpu_arch = property(properties, "ro.product.cpu.abi");
  info.resolution = resolution;
  info.unlocked = unlocked_from_properties(properties);
  info.current_slot = slot_from_properties(properties);

  info.kernel_version = trimmed(kernel_release);
  if (info.kernel_version.empty()) {
    info.kernel_version = property(properties, "ro.kernel.version");
  }

  info.model =
      first_property(properties, {"ro.product.model", "ro.product.marketname",
                                  "ro.product.name"});
  info.codename =
      first_property(properties, {"ro.product.device", "ro.product.name",
                                  "ro.product.product.device"});
  info.build = first_property(properties, {"ro.build.version.incremental",
                                           "ro.build.display.id"});
  info.build_date = format_build_date(property(properties, "ro.build.date"));

  info.selinux = trimmed(selinux_state);
  if (info.selinux.empty()) {
    info.selinux = property(properties, "ro.boot.selinux");
  }

  info.bootloader = property(properties, "ro.secureboot.lockstate");
  if (info.bootloader.empty()) {
    if (info.unlocked.has_value()) {
      info.bootloader = *info.unlocked ? "unlocked" : "locked";
    } else {
      const std::string raw_bootloader = property(properties, "ro.bootloader");
      if (!raw_bootloader.empty() && lowered(raw_bootloader) != "unknown") {
        info.bootloader = raw_bootloader;
      }
    }
  }
  return info;
}

}  // namespace ft::domain
