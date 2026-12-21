#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device_info.h"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::services {

struct DeviceInfoResult {
  domain::DeviceInfo info;
  std::vector<std::string> warnings;
};

// Collects device detail fields through `adb shell`:
//   getprop
//   wm size
//   uname -r
//   getenforce
//
// The target must be an ADB device in the "device" state. `getprop` is
// required because most fields come from it; the other commands are
// best-effort so one unavailable source does not hide all remaining details.
class DeviceInfoService {
 public:
  explicit DeviceInfoService(platform::Runner runner = platform::run);

  [[nodiscard]] core::Result<DeviceInfoResult> collect(
      const std::optional<std::string>& serial, const domain::ToolPaths& tools,
      const platform::ProcessOptions& process) const;

 private:
  platform::Runner runner_;
  DeviceService device_service_;
};

}  // namespace ft::services
