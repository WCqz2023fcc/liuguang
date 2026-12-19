#pragma once

#include <string>
#include <vector>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device.h"
#include "platform/process.h"

namespace ft::services {

struct DeviceEnumeration {
  std::vector<domain::Device> devices;
  std::vector<std::string> warnings;
};

// Enumerates devices reported by both `adb devices -l` and
// `fastboot devices -l`. The transport is recorded on each Device but entries
// are not merged here; serials seen from both tools are reported as warnings.
class DeviceEnumerator {
 public:
  explicit DeviceEnumerator(platform::Runner runner = platform::run);

  // Runs adb and fastboot concurrently. A tool failure or parse failure is
  // returned as an error; a cancellation from either transport takes
  // precedence, otherwise adb's error wins if both fail. Runner exceptions are
  // mapped to ErrorCode::Internal. A device list is never fabricated.
  [[nodiscard]] core::Result<DeviceEnumeration> enumerate(
      const domain::ToolPaths& tools, const platform::ProcessOptions& options) const;

 private:
  platform::Runner runner_;
};

}  // namespace ft::services
