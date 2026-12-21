#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"

namespace ft::domain {

// Values collected through `adb shell` for the device dashboard. The service
// layer owns device selection and command execution; these functions only
// parse already-captured output.
struct StorageMetrics {
  std::uint64_t total_bytes = 0;
  std::uint64_t used_bytes = 0;
  std::uint64_t available_bytes = 0;
  int used_percent = 0;
};

struct MemoryMetrics {
  std::uint64_t total_bytes = 0;
  std::uint64_t used_bytes = 0;
  std::uint64_t available_bytes = 0;
  int used_percent = 0;
};

struct BatteryMetrics {
  int percent = 0;
  std::optional<double> temperature_c;
};

struct CpuFrequency {
  int core = 0;
  int current_mhz = 0;
  int max_mhz = 0;
  int percent = 0;
};

struct DeviceMetrics {
  std::string serial;
  StorageMetrics storage;
  MemoryMetrics memory;
  BatteryMetrics battery;
  std::vector<CpuFrequency> cpu_frequencies;
};

// Parses `df -k /data` output. The /data row must have numeric 1K-block,
// used, available and use% columns. used_percent is computed from the block
// counts so it is consistent with the displayed used/total pair.
core::Result<StorageMetrics> parse_df_storage(std::string_view output);

// Parses /proc/meminfo. MemAvailable is used when present; older kernels fall
// back to MemFree + Buffers + Cached.
core::Result<MemoryMetrics> parse_meminfo(std::string_view output);

// Parses `dumpsys battery`. level/scale determine the percentage and
// temperature is reported in tenths of a degree Celsius.
core::Result<BatteryMetrics> parse_battery_dumpsys(std::string_view output);

// Parses lines of the form "<core> <current_khz> <max_khz>". Results are
// sorted by core; a missing/zero max frequency is replaced by the current
// frequency for the progress bar.
core::Result<std::vector<CpuFrequency>> parse_cpu_frequencies(std::string_view output);

}  // namespace ft::domain
