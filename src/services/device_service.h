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

enum class DeviceWaitMode {
  Any,
  Adb,
  Fastboot,
};

struct ModeWaitOptions {
  WaitOptions wait;
  // Only used with DeviceWaitMode::Fastboot: when the target is in a ready ADB
  // state, run `adb -s <serial> reboot bootloader` once and keep polling.
  bool auto_enter_fastboot = false;
  // Checked at the start of every poll iteration. Returning true ends the wait
  // with core::ErrorCode::Cancelled.
  std::function<bool()> cancelled;
  // When true, a poll that finds the target already matching the requested
  // mode is only accepted after a poll observed the target absent or with a
  // state token different from previous_state_token. Used after a reboot so a
  // stale pre-reboot reading cannot satisfy the wait.
  bool require_leave = false;
  // Raw state token observed before a reboot (for example "device",
  // "fastboot" or "fastbootd").
  std::string previous_state_token;
};

struct ModeWaitResult {
  bool reached = false;
  // True when the target serial is absent while another serial is visible.
  bool serial_changed = false;
  std::string changed_serial;
  // True when the deadline expired before the requested mode was reached.
  bool timed_out = false;
  std::string serial;
  DeviceWaitMode mode = DeviceWaitMode::Any;
  std::optional<domain::DeviceGroup> device;
  // Last observed devices and warnings. Also populated for serial-change and
  // timeout results so callers can refresh their UI.
  std::vector<domain::DeviceGroup> devices;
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
      const domain::ToolPaths& tools, const platform::ProcessOptions& process,
      bool resolve_fastboot_codenames = false) const;

  // Runs both observations, parses them and groups observations by serial.
  // Duplicate warnings produced by the enumerator and by grouping are merged.
  [[nodiscard]] core::Result<DeviceList> list(const domain::ToolPaths& tools,
                                              const platform::ProcessOptions& process,
                                              bool resolve_fastboot_codenames = false) const;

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

  // Polls until the serial is observed in the requested mode:
  // - Adb matches ADB-side states (device/recovery/sideload/unauthorized/
  //   offline/authorizing) or any group reported by the adb transport.
  // - Fastboot matches Fastboot and Fastbootd.
  // - Any matches rebootable ready states (AdbDevice, Recovery, Sideload,
  //   Fastboot, Fastbootd).
  // If the target serial is absent while another serial is visible, returns
  // immediately with serial_changed=true and changed_serial set. If the target
  // is absent and no devices are visible, keeps polling until the timeout.
  // With mode==Fastboot and auto_enter_fastboot, a ready ADB target is rebooted
  // once with `adb -s <serial> reboot bootloader`. With require_leave, a
  // matching target is accepted only after a poll observed it absent or with a
  // state token other than previous_state_token. Four consecutive observation
  // failures (>3) return the original observation error; a cancellation
  // callback returning true returns ErrorCode::Cancelled.
  [[nodiscard]] core::Result<ModeWaitResult> wait_for_mode(
      const std::string& serial, DeviceWaitMode mode,
      const ModeWaitOptions& options) const;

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
