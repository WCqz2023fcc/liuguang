#include "domain/device_metrics.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <optional>
#include <string>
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

std::optional<std::uint64_t> parse_u64(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  std::uint64_t value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

std::optional<int> parse_int(std::string_view text) {
  if (text.empty()) {
    return std::nullopt;
  }
  int value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

int rounded_percent(std::uint64_t part, std::uint64_t whole) {
  if (whole == 0 || part == 0) {
    return 0;
  }
  if (part >= whole) {
    return 100;
  }
  const long double ratio =
      static_cast<long double>(part) * 100.0L / static_cast<long double>(whole);
  const int percent = static_cast<int>(ratio + 0.5L);
  return std::clamp(percent, 0, 100);
}

std::optional<std::uint64_t> kib_to_bytes(std::uint64_t kib) {
  if (kib > std::numeric_limits<std::uint64_t>::max() / 1024U) {
    return std::nullopt;
  }
  return kib * 1024U;
}

std::optional<std::uint64_t> add_checked(std::uint64_t left, std::uint64_t right) {
  if (left > std::numeric_limits<std::uint64_t>::max() - right) {
    return std::nullopt;
  }
  return left + right;
}

std::optional<int> mhz_from_khz(std::uint64_t khz) {
  const std::uint64_t mhz = khz / 1000U + (khz % 1000U >= 500U ? 1U : 0U);
  if (mhz > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
    return std::nullopt;
  }
  return static_cast<int>(mhz);
}

std::optional<std::uint64_t> find_kb_value(
    const std::vector<std::vector<std::string>>& rows, std::string_view key) {
  for (const auto& row : rows) {
    if (row.size() >= 2U && row[0] == key) {
      return parse_u64(row[1]);
    }
  }
  return std::nullopt;
}

std::string line_message(std::size_t line_number, std::string_view message) {
  return "line " + std::to_string(line_number) + ": " + std::string(message);
}

}  // namespace

core::Result<StorageMetrics> parse_df_storage(std::string_view output) {
  const auto lines = core::split_text_lines(output);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto trimmed = core::trim_ascii(lines[i]);
    if (trimmed.empty()) {
      continue;
    }
    const auto tokens = core::split_whitespace(trimmed);
    if (tokens.size() < 6U || tokens[4].back() != '%') {
      continue;
    }
    // Some Android releases resolve /data to a per-user bind mount and print
    // /data/user/0 as the mount point. Accept both the exact mount and its
    // per-user children instead of dropping the only usable df row.
    const std::string_view mount_point = tokens[5];
    if (mount_point != "/data" && !mount_point.starts_with("/data/")) {
      continue;
    }
    const auto total_kib = parse_u64(tokens[1]);
    const auto used_kib = parse_u64(tokens[2]);
    const auto available_kib = parse_u64(tokens[3]);
    if (!total_kib.has_value() || !used_kib.has_value() || !available_kib.has_value()) {
      continue;
    }
    const auto total_bytes = kib_to_bytes(*total_kib);
    const auto used_bytes = kib_to_bytes(*used_kib);
    const auto available_bytes = kib_to_bytes(*available_kib);
    if (!total_bytes.has_value() || !used_bytes.has_value() ||
        !available_bytes.has_value() || *total_bytes == 0U) {
      return parse_error(
          std::string("df: invalid /data row at ") + line_message(i + 1U, "numeric overflow or zero size"),
          output);
    }
    if (*used_bytes > *total_bytes) {
      return parse_error(
          std::string("df: /data row reports used space above total size at ") +
              line_message(i + 1U, "inconsistent block counts"),
          output);
    }
    StorageMetrics metrics;
    metrics.total_bytes = *total_bytes;
    metrics.used_bytes = *used_bytes;
    metrics.available_bytes = *available_bytes;
    metrics.used_percent = rounded_percent(*used_bytes, *total_bytes);
    return metrics;
  }
  return parse_error("df: no /data or /data/... row with numeric 1K-block columns found",
                     output);
}

core::Result<MemoryMetrics> parse_meminfo(std::string_view output) {
  std::vector<std::vector<std::string>> rows;
  for (const std::string& line : core::split_text_lines(output)) {
    const auto tokens = core::split_whitespace(core::trim_ascii(line));
    if (!tokens.empty()) {
      rows.push_back(tokens);
    }
  }

  const auto total_kib = find_kb_value(rows, "MemTotal:");
  if (!total_kib.has_value() || *total_kib == 0U) {
    return parse_error("meminfo: MemTotal is missing or invalid", output);
  }

  std::optional<std::uint64_t> available_kib = find_kb_value(rows, "MemAvailable:");
  if (!available_kib.has_value()) {
    const auto free_kib = find_kb_value(rows, "MemFree:");
    if (!free_kib.has_value()) {
      return parse_error("meminfo: MemAvailable and MemFree are both missing", output);
    }
    std::uint64_t total_available = *free_kib;
    for (const char* key : {"Buffers:", "Cached:"}) {
      const auto extra = find_kb_value(rows, key);
      if (!extra.has_value()) {
        continue;
      }
      const auto sum = add_checked(total_available, *extra);
      if (!sum.has_value()) {
        return parse_error("meminfo: fallback available memory overflows", output);
      }
      total_available = *sum;
    }
    available_kib = total_available;
  }

  const std::uint64_t total = *total_kib;
  const std::uint64_t available = std::min(*available_kib, total);
  const auto total_bytes = kib_to_bytes(total);
  const auto available_bytes = kib_to_bytes(available);
  if (!total_bytes.has_value() || !available_bytes.has_value()) {
    return parse_error("meminfo: memory size overflows 64-bit byte count", output);
  }
  const std::uint64_t used_bytes = *total_bytes - *available_bytes;

  MemoryMetrics metrics;
  metrics.total_bytes = *total_bytes;
  metrics.available_bytes = *available_bytes;
  metrics.used_bytes = used_bytes;
  metrics.used_percent = rounded_percent(used_bytes, *total_bytes);
  return metrics;
}

core::Result<BatteryMetrics> parse_battery_dumpsys(std::string_view output) {
  std::optional<int> level;
  std::optional<int> scale;
  std::optional<int> temperature_tenths;

  for (const std::string& line : core::split_text_lines(output)) {
    const auto tokens = core::split_whitespace(core::trim_ascii(line));
    if (tokens.size() < 2U) {
      continue;
    }
    if (tokens[0] == "level:") {
      level = parse_int(tokens[1]);
      if (!level.has_value()) {
        return parse_error("battery: level is not an integer", output);
      }
    } else if (tokens[0] == "scale:") {
      scale = parse_int(tokens[1]);
      if (!scale.has_value()) {
        return parse_error("battery: scale is not an integer", output);
      }
    } else if (tokens[0] == "temperature:") {
      temperature_tenths = parse_int(tokens[1]);
      if (!temperature_tenths.has_value()) {
        return parse_error("battery: temperature is not an integer", output);
      }
    }
  }

  if (!level.has_value()) {
    return parse_error("battery: level field is missing", output);
  }
  const int effective_scale = scale.has_value() ? *scale : 100;
  if (effective_scale <= 0 || *level < 0) {
    return parse_error("battery: level or scale is outside the valid range", output);
  }
  BatteryMetrics metrics;
  metrics.percent = rounded_percent(static_cast<std::uint64_t>(*level),
                                    static_cast<std::uint64_t>(effective_scale));
  if (temperature_tenths.has_value()) {
    metrics.temperature_c =
        static_cast<double>(*temperature_tenths) / 10.0;
  }
  return metrics;
}

core::Result<std::vector<CpuFrequency>> parse_cpu_frequencies(std::string_view output) {
  std::vector<CpuFrequency> entries;
  const auto lines = core::split_text_lines(output);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto trimmed = core::trim_ascii(lines[i]);
    if (trimmed.empty()) {
      continue;
    }
    const auto tokens = core::split_whitespace(trimmed);
    if (tokens.size() != 3U) {
      return parse_error(
          line_message(i + 1U, "expected '<core> <current_khz> <max_khz>'"), output);
    }
    const auto core = parse_u64(tokens[0]);
    const auto current_khz = parse_u64(tokens[1]);
    const auto max_khz = parse_u64(tokens[2]);
    if (!core.has_value() || !current_khz.has_value() || !max_khz.has_value()) {
      return parse_error(line_message(i + 1U, "CPU frequency columns must be unsigned integers"),
                         output);
    }
    if (*core > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
      return parse_error(line_message(i + 1U, "CPU core index is too large"), output);
    }
    const auto current_mhz = mhz_from_khz(*current_khz);
    const auto max_mhz = mhz_from_khz(*max_khz);
    if (!current_mhz.has_value() || !max_mhz.has_value()) {
      return parse_error(line_message(i + 1U, "CPU frequency is out of range"), output);
    }

    CpuFrequency entry;
    entry.core = static_cast<int>(*core);
    entry.current_mhz = *current_mhz;
    entry.max_mhz = *max_mhz > 0 ? *max_mhz : *current_mhz;
    entry.percent =
        rounded_percent(static_cast<std::uint64_t>(entry.current_mhz),
                        static_cast<std::uint64_t>(entry.max_mhz));
    entries.push_back(entry);
  }

  if (entries.empty()) {
    return parse_error("cpu: no CPU frequency rows found", output);
  }
  std::sort(entries.begin(), entries.end(),
            [](const CpuFrequency& left, const CpuFrequency& right) {
              return left.core < right.core;
            });
  for (std::size_t i = 1U; i < entries.size(); ++i) {
    if (entries[i - 1U].core == entries[i].core) {
      return parse_error("cpu: duplicate CPU core " + std::to_string(entries[i].core), output);
    }
  }
  return entries;
}

}  // namespace ft::domain
