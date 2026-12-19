#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device.h"
#include "domain/device_state.h"
#include "platform/process.h"
#include "services/device_enumerator.h"

namespace ft::services {

struct DeviceList {
  std::vector<domain::DeviceGroup> devices;
  std::vector<std::string> warnings;
};

struct WaitOptions {
  domain::ToolPaths tools;
  platform::ProcessOptions process;
  // 0 means no overall deadline. Positive values are an overall deadline.
  std::chrono::milliseconds timeout{60000};
  // Must be at least 100 ms.
  std::chrono::milliseconds poll_interval{500};
};

struct WaitResult {
  bool reached = false;
  std::string serial;
  domain::DeviceState target = domain::DeviceState::Unknown;
  std::vector<domain::DeviceGroup> devices;
  std::optional<domain::DeviceGroup> target_device;
  std::vector<std::string> warnings;
  std::size_t polls = 0;
};

class DeviceService {
 public:
  using NowFn = std::function<std::chrono::steady_clock::time_point()>;
  using SleepFn = std::function<void(std::chrono::milliseconds)>;

  explicit DeviceService(platform::Runner runner = platform::run, NowFn now = {},
                         SleepFn sleep = {});

  [[nodiscard]] core::Result<DeviceEnumeration> enumerate(
      const domain::ToolPaths& tools, const platform::ProcessOptions& process) const;

  // Runs both observations, parses them and groups observations by serial.
  // Duplicate warnings produced by the enumerator and by grouping are merged.
  [[nodiscard]] core::Result<DeviceList> list(const domain::ToolPaths& tools,
                                              const platform::ProcessOptions& process) const;

  [[nodiscard]] core::Result<domain::DeviceGroup> select(
      const std::optional<std::string>& serial, const domain::ToolPaths& tools,
      const platform::ProcessOptions& process) const;

  // Polls until the serial reaches target. On timeout returns a value with
  // reached=false and the last successful observation. Four consecutive
  // observation failures (>3) return the original observation error.
  [[nodiscard]] core::Result<WaitResult> wait_for(const std::string& serial,
                                                   domain::DeviceState target,
                                                   const WaitOptions& options) const;

  // Waits until fastboot reports the serial and adb no longer does. This
  // function only observes; the caller is responsible for triggering the
  // reboot into fastboot.
  [[nodiscard]] core::Result<WaitResult> enter_fastboot(const std::string& serial,
                                                        const WaitOptions& options) const;

 private:
  using DevicePredicate = std::function<bool(const domain::DeviceGroup*)>;

  [[nodiscard]] core::Result<WaitResult> wait_until(const std::string& serial,
                                                    domain::DeviceState target,
                                                    const DevicePredicate& predicate,
                                                    const WaitOptions& options) const;

  DeviceEnumerator enumerator_;
  NowFn now_;
  SleepFn sleep_;
};

}  // namespace ft::services
