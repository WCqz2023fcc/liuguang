#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device.h"
#include "domain/device_state.h"
#include "domain/output_parser.h"
#include "platform/process.h"
#include "services/device_enumerator.h"

namespace ft::services {

// 0 means no deadline. The upper bound prevents time_point overflow.
inline constexpr std::chrono::milliseconds kMaxWaitTimeout{30LL * 24 * 60 * 60 * 1000};
inline constexpr std::chrono::milliseconds kMinPollInterval{100};

struct DeviceList {
  std::vector<domain::DeviceGroup> devices;
  std::vector<std::string> warnings;
};

struct WaitOptions {
  domain::ToolPaths tools;
  platform::ProcessOptions process;
  // 0 means no overall deadline. Positive values are an overall deadline.
  std::chrono::milliseconds timeout{60000};
  // Must be at least 100 ms and at most kMaxWaitTimeout.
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

struct GetvarResult {
  std::string serial;
  std::string variable;
  std::vector<domain::GetvarEntry> entries;
  std::vector<std::string> warnings;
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

  // Selection plus the fastboot/fastbootd state check used by write/read
  // operations. No device is selected when multiple devices are present
  // without an explicit serial.
  [[nodiscard]] core::Result<domain::DeviceGroup> select_fastboot(
      const std::optional<std::string>& serial, const domain::ToolPaths& tools,
      const platform::ProcessOptions& process) const;

  // Polls until the serial reaches target. On timeout returns a value with
  // reached=false and the last successful observation. Four consecutive
  // observation failures (>3) return the original observation error.
  [[nodiscard]] core::Result<WaitResult> wait_for(const std::string& serial,
                                                   domain::DeviceState target,
                                                   const WaitOptions& options) const;

  // Selects a fastboot device, sends `adb reboot bootloader` when needed, then
  // waits until adb no longer reports the serial and fastboot reports it.
  [[nodiscard]] core::Result<WaitResult> enter_fastboot(const std::string& serial,
                                                        const WaitOptions& options) const;

  // Selects a fastboot device and reads one getvar value (or "all"). Fastboot
  // stdout and stderr are merged in the pipe layer before parsing.
  [[nodiscard]] core::Result<GetvarResult> getvar(const std::optional<std::string>& serial,
                                                   std::string_view variable,
                                                   const domain::ToolPaths& tools,
                                                   const platform::ProcessOptions& process) const;

 private:
  using DevicePredicate = std::function<bool(const domain::DeviceGroup*)>;

  [[nodiscard]] core::Result<WaitResult> wait_until(const std::string& serial,
                                                    domain::DeviceState target,
                                                    const DevicePredicate& predicate,
                                                    const WaitOptions& options) const;

  platform::Runner runner_;
  DeviceEnumerator enumerator_;
  NowFn now_;
  SleepFn sleep_;
};

}  // namespace ft::services
