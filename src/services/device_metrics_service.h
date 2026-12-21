#pragma once

#include <optional>
#include <string>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device_metrics.h"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::services {

// Collects live device dashboard metrics through `adb shell`:
//   df -k /data
//   cat /proc/meminfo
//   dumpsys battery
//   per-core cpufreq (current and max)
//
// The target must be an ADB device in the "device" state. Selection uses the
// same DeviceService rules as the CLI; output parsing lives in domain.
class DeviceMetricsService {
 public:
  explicit DeviceMetricsService(platform::Runner runner = platform::run);

  [[nodiscard]] core::Result<domain::DeviceMetrics> collect(
      const std::optional<std::string>& serial, const domain::ToolPaths& tools,
      const platform::ProcessOptions& process) const;

 private:
  platform::Runner runner_;
  DeviceService device_service_;
};

}  // namespace ft::services
