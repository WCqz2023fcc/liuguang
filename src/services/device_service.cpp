#include "services/device_service.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "core/error.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

constexpr int kMaxConsecutiveObservationFailures = 3;

void append_unique(std::vector<std::string>& target, const std::vector<std::string>& source) {
  for (const auto& warning : source) {
    if (std::find(target.begin(), target.end(), warning) == target.end()) {
      target.push_back(warning);
    }
  }
}

std::optional<core::Error> validate_serial(std::string_view serial) {
  if (domain::is_valid_serial(serial)) {
    return std::nullopt;
  }
  return core::Error{core::ErrorCode::Usage,
                     "invalid device serial '" + std::string(serial) + "'",
                     "use visible ASCII without whitespace"};
}

std::optional<core::Error> validate_wait_options(const WaitOptions& options) {
  if (options.timeout < std::chrono::milliseconds::zero()) {
    return core::Error{core::ErrorCode::Usage, "timeout must not be negative",
                       "use 0 for no timeout or a positive number of milliseconds"};
  }
  if (options.timeout > kMaxWaitTimeout) {
    return core::Error{core::ErrorCode::Usage, "timeout is too large",
                       "use 0 for no timeout or at most 30 days"};
  }
  if (options.poll_interval < kMinPollInterval) {
    return core::Error{core::ErrorCode::Usage,
                       "poll interval must be at least " +
                           std::to_string(kMinPollInterval.count()) + " ms",
                       "increase the poll interval"};
  }
  if (options.poll_interval > kMaxWaitTimeout) {
    return core::Error{core::ErrorCode::Usage, "poll interval is too large",
                       "use at most 30 days"};
  }
  return std::nullopt;
}

std::vector<std::string> observation_context(const domain::DeviceGroup& device) {
  std::vector<std::string> context;
  for (const auto& observation : device.observations) {
    std::string line = "observed: ";
    line += domain::to_string(observation.transport);
    line += "=";
    line += domain::to_string(observation.state);
    if (!observation.raw_state.empty()) {
      line += " (raw=";
      line += observation.raw_state;
      line += ")";
    }
    context.push_back(std::move(line));
  }
  return context;
}

std::string detected_serials(const std::vector<domain::DeviceGroup>& devices) {
  if (devices.empty()) {
    return {};
  }
  std::vector<std::string> serials;
  serials.reserve(devices.size());
  for (const auto& device : devices) {
    serials.push_back(device.serial);
  }
  std::sort(serials.begin(), serials.end());
  std::string out = "detected:";
  for (const auto& serial : serials) {
    out += " " + serial;
  }
  return out;
}

core::Result<domain::DeviceGroup> require_fastboot_device(
    const std::vector<domain::DeviceGroup>& devices,
    const std::optional<std::string>& serial) {
  auto selected = domain::select_device(devices, serial);
  if (!selected.ok()) {
    return selected.error();
  }
  const domain::DeviceGroup& device = selected.value();
  if (device.state == domain::DeviceState::Unauthorized) {
    return core::Error{core::ErrorCode::Unauthorized,
                       "device '" + device.serial + "' is unauthorized",
                       "authorize USB debugging on the device and retry",
                       observation_context(device)};
  }
  if (device.state != domain::DeviceState::Fastboot &&
      device.state != domain::DeviceState::Fastbootd) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + device.serial + "' is in state '" +
                           std::string(domain::to_string(device.state)) +
                           "', not fastboot",
                       "reboot the device to bootloader (or fastbootd) and retry",
                       observation_context(device)};
  }
  return device;
}

bool state_is_adb_side(domain::DeviceState state) {
  switch (state) {
    case domain::DeviceState::AdbDevice:
    case domain::DeviceState::Recovery:
    case domain::DeviceState::Sideload:
    case domain::DeviceState::Unauthorized:
    case domain::DeviceState::Offline:
    case domain::DeviceState::Authorizing:
      return true;
    case domain::DeviceState::Unknown:
    case domain::DeviceState::Fastboot:
    case domain::DeviceState::Fastbootd:
    case domain::DeviceState::Host:
      return false;
  }
  return false;
}

bool state_is_ready(domain::DeviceState state) {
  switch (state) {
    case domain::DeviceState::AdbDevice:
    case domain::DeviceState::Recovery:
    case domain::DeviceState::Sideload:
    case domain::DeviceState::Fastboot:
    case domain::DeviceState::Fastbootd:
      return true;
    case domain::DeviceState::Unknown:
    case domain::DeviceState::Offline:
    case domain::DeviceState::Unauthorized:
    case domain::DeviceState::Authorizing:
    case domain::DeviceState::Host:
      return false;
  }
  return false;
}

bool mode_matches(const domain::DeviceGroup& device, DeviceWaitMode mode) {
  switch (mode) {
    case DeviceWaitMode::Any:
      return state_is_ready(device.state);
    case DeviceWaitMode::Adb:
      return state_is_adb_side(device.state) ||
             device.has_transport(domain::DeviceTransport::Adb);
    case DeviceWaitMode::Fastboot:
      return device.state == domain::DeviceState::Fastboot ||
             device.state == domain::DeviceState::Fastbootd;
  }
  return false;
}

// A device is ready for `adb reboot bootloader` only in a state that can
// actually execute the command: unauthorized/offline/authorizing targets keep
// polling until the user resolves them.
bool adb_ready_for_reboot(const domain::DeviceGroup& device) {
  if (!device.has_transport(domain::DeviceTransport::Adb)) {
    return false;
  }
  return device.state == domain::DeviceState::AdbDevice ||
         device.state == domain::DeviceState::Recovery ||
         device.state == domain::DeviceState::Sideload;
}

// True when the observed state token(s) no longer match the token seen before
// a reboot. Both raw tool tokens and the canonical state name are compared so
// e.g. raw "bootloader" still matches canonical "fastboot".
bool observed_state_differs(const domain::DeviceGroup& device,
                            std::string_view previous_state_token) {
  if (previous_state_token.empty()) {
    return !device.observations.empty();
  }
  if (domain::to_string(device.state) == previous_state_token) {
    return false;
  }
  for (const domain::Device& observation : device.observations) {
    if (!observation.raw_state.empty() &&
        observation.raw_state == previous_state_token) {
      return false;
    }
  }
  return true;
}

std::string first_observed_serial(const std::vector<domain::DeviceGroup>& devices) {
  std::vector<std::string> serials;
  serials.reserve(devices.size());
  for (const domain::DeviceGroup& device : devices) {
    serials.push_back(device.serial);
  }
  std::sort(serials.begin(), serials.end());
  return serials.empty() ? std::string() : serials.front();
}

}  // namespace

DeviceService::DeviceService(platform::Runner runner, NowFn now, SleepFn sleep)
    : runner_(std::move(runner)),
      enumerator_(runner_),
      now_(std::move(now)),
      sleep_(std::move(sleep)) {
  if (!now_) {
    now_ = [] { return std::chrono::steady_clock::now(); };
  }
  if (!sleep_) {
    sleep_ = [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); };
  }
}

core::Result<DeviceEnumeration> DeviceService::enumerate(
    const domain::ToolPaths& tools, const platform::ProcessOptions& process,
    bool resolve_fastboot_codenames) const {
  return enumerator_.enumerate(tools, process, resolve_fastboot_codenames);
}

core::Result<DeviceList> DeviceService::list(const domain::ToolPaths& tools,
                                             const platform::ProcessOptions& process,
                                             bool resolve_fastboot_codenames) const {
  auto enumerated = enumerator_.enumerate(tools, process, resolve_fastboot_codenames);
  if (!enumerated.ok()) {
    return enumerated.error();
  }

  auto grouped = domain::group_devices(enumerated.value().devices);
  DeviceList result;
  result.devices = std::move(grouped.devices);
  result.warnings = std::move(enumerated.value().warnings);
  append_unique(result.warnings, grouped.warnings);
  return result;
}

core::Result<domain::DeviceGroup> DeviceService::select(
    const std::optional<std::string>& serial, const domain::ToolPaths& tools,
    const platform::ProcessOptions& process) const {
  auto listed = list(tools, process);
  if (!listed.ok()) {
    return listed.error();
  }
  return domain::select_device(listed.value().devices, serial);
}

core::Result<domain::DeviceGroup> DeviceService::select_fastboot(
    const std::optional<std::string>& serial, const domain::ToolPaths& tools,
    const platform::ProcessOptions& process) const {
  auto listed = list(tools, process);
  if (!listed.ok()) {
    return listed.error();
  }
  return require_fastboot_device(listed.value().devices, serial);
}

core::Result<WaitResult> DeviceService::wait_for(const std::string& serial,
                                                 domain::DeviceState target,
                                                 const WaitOptions& options) const {
  if (const auto invalid = validate_serial(serial)) {
    return *invalid;
  }
  return wait_until(
      serial, target,
      [target](const domain::DeviceGroup* device) {
        return device != nullptr && domain::group_matches(*device, target);
      },
      options);
}

core::Result<ModeWaitResult> DeviceService::wait_for_mode(
    const std::string& serial, DeviceWaitMode mode,
    const ModeWaitOptions& options) const {
  if (const auto invalid = validate_serial(serial)) {
    return *invalid;
  }
  if (const auto invalid = validate_wait_options(options.wait)) {
    return *invalid;
  }

  ModeWaitResult result;
  result.serial = serial;
  result.mode = mode;

  const bool has_deadline = options.wait.timeout.count() > 0;
  const auto start = now_();
  const auto deadline = start + options.wait.timeout;
  int consecutive_failures = 0;
  // Without require_leave the target may match on the first observation.
  bool left_previous_state = !options.require_leave;
  bool reboot_requested = false;

  for (;;) {
    if (options.cancelled && options.cancelled()) {
      return core::Error{core::ErrorCode::Cancelled,
                         "wait for device mode was cancelled",
                         "start the operation again when ready"};
    }
    if (has_deadline && now_() >= deadline) {
      result.timed_out = true;
      return result;
    }

    platform::ProcessOptions observation_process = options.wait.process;
    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        result.timed_out = true;
        return result;
      }
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (observation_process.timeout.count() <= 0 ||
          observation_process.timeout > remaining_ms) {
        observation_process.timeout = remaining_ms;
      }
    }

    auto observed = list(options.wait.tools, observation_process);
    ++result.polls;
    if (!observed.ok()) {
      if (observed.error().code == core::ErrorCode::Cancelled) {
        return observed.error();
      }
      // A failure caused by the overall deadline is a timeout result, not an
      // observation error, even when it is the fourth consecutive failure.
      if (has_deadline && now_() >= deadline) {
        result.timed_out = true;
        return result;
      }
      ++consecutive_failures;
      if (consecutive_failures > kMaxConsecutiveObservationFailures) {
        return observed.error();
      }
    } else {
      consecutive_failures = 0;
      result.warnings = std::move(observed.value().warnings);
      result.devices = std::move(observed.value().devices);

      const domain::DeviceGroup* device = domain::find_device(result.devices, serial);
      if (device == nullptr) {
        result.device.reset();
        left_previous_state = true;
        if (!result.devices.empty()) {
          result.serial_changed = true;
          result.changed_serial = first_observed_serial(result.devices);
          return result;
        }
      } else {
        result.device = *device;
        if (!left_previous_state &&
            observed_state_differs(*device, options.previous_state_token)) {
          left_previous_state = true;
        }
        if (left_previous_state && mode_matches(*device, mode)) {
          result.reached = true;
          return result;
        }
        if (mode == DeviceWaitMode::Fastboot && options.auto_enter_fastboot &&
            !reboot_requested && adb_ready_for_reboot(*device)) {
          reboot_requested = true;
          domain::AdbCommandBuilder adb(options.wait.tools.adb);
          adb.serial(serial);
          const domain::Command reboot_command = adb.reboot("bootloader");
          auto reboot = run_tool(runner_, reboot_command.argv, options.wait.process,
                                 "adb", "--adb-path");
          if (!reboot.ok()) {
            return reboot.error();
          }
        }
      }
    }

    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        result.timed_out = true;
        return result;
      }
      auto interval = options.wait.poll_interval;
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (interval > remaining_ms) {
        interval = remaining_ms;
      }
      sleep_(interval);
    } else {
      sleep_(options.wait.poll_interval);
    }
  }
}

core::Result<WaitResult> DeviceService::enter_fastboot(const std::string& serial,
                                                       const WaitOptions& options) const {
  if (const auto invalid = validate_wait_options(options)) {
    return *invalid;
  }
  if (const auto invalid = validate_serial(serial)) {
    return *invalid;
  }

  auto listed = list(options.tools, options.process);
  if (!listed.ok()) {
    return listed.error();
  }
  const domain::DeviceGroup* device = domain::find_device(listed.value().devices, serial);
  if (device == nullptr) {
    std::vector<std::string> context;
    const std::string detected = detected_serials(listed.value().devices);
    if (!detected.empty()) {
      context.push_back(detected);
    }
    return core::Error{core::ErrorCode::DeviceNotFound,
                       "device '" + serial + "' is not connected",
                       "connect the device or check --serial", std::move(context)};
  }

  if (device->state == domain::DeviceState::Unauthorized) {
    return core::Error{core::ErrorCode::Unauthorized,
                       "device '" + serial + "' is unauthorized",
                       "authorize USB debugging on the device and retry",
                       observation_context(*device)};
  }
  if (device->state == domain::DeviceState::Offline) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + serial + "' is offline",
                       "reconnect the device and retry", observation_context(*device)};
  }
  if (device->has_transport(domain::DeviceTransport::Fastboot)) {
    return wait_until(
        serial, domain::DeviceState::Fastboot,
        [](const domain::DeviceGroup* current) {
          return current != nullptr && domain::is_fastboot_only(*current);
        },
        options);
  }
  if (!device->has_transport(domain::DeviceTransport::Adb)) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + serial + "' is not in adb or fastboot",
                       "check the device state and retry", observation_context(*device)};
  }

  domain::AdbCommandBuilder adb(options.tools.adb);
  const domain::Command reboot_command = adb.serial(serial).reboot("bootloader");
  auto reboot = run_tool(runner_, reboot_command.argv, options.process, "adb", "--adb-path");
  if (!reboot.ok()) {
    return reboot.error();
  }

  return wait_until(
      serial, domain::DeviceState::Fastboot,
      [](const domain::DeviceGroup* current) {
        return current != nullptr && domain::is_fastboot_only(*current);
      },
      options);
}

core::Result<GetvarResult> DeviceService::getvar(const std::optional<std::string>& serial,
                                                 std::string_view variable,
                                                 const domain::ToolPaths& tools,
                                                 const platform::ProcessOptions& process) const {
  if (serial && !domain::is_valid_serial(*serial)) {
    return core::Error{core::ErrorCode::Usage,
                       "invalid device serial '" + *serial + "'",
                       "use visible ASCII without whitespace"};
  }
  {
    const domain::FastbootCommandBuilder validator(tools.fastboot);
    auto valid = validator.getvar(variable);
    if (!valid.ok()) {
      return valid.error();
    }
  }

  auto listed = list(tools, process);
  if (!listed.ok()) {
    return listed.error();
  }

  auto selected = require_fastboot_device(listed.value().devices, serial);
  if (!selected.ok()) {
    return selected.error();
  }
  const domain::DeviceGroup& device = selected.value();

  domain::FastbootCommandBuilder builder(tools.fastboot);
  builder.serial(device.serial);
  auto command = builder.getvar(variable);
  if (!command.ok()) {
    return command.error();
  }

  platform::ProcessOptions merged_process = process;
  merged_process.merge_stderr = true;
  auto run = run_tool(runner_, command.value().argv, merged_process, "fastboot",
                      "--fastboot-path");
  if (!run.ok()) {
    return run.error();
  }

  auto parsed = domain::parse_getvar(run.value().stdout_text);
  if (!parsed.ok()) {
    auto error = parsed.error();
    replace_with_process_context(error, command.value().argv, run.value(), true);
    return error;
  }

  GetvarResult result;
  result.serial = device.serial;
  result.variable = std::string(variable);
  result.entries = std::move(parsed.value().entries);
  result.warnings = listed.value().warnings;
  append_unique(result.warnings, parsed.value().warnings);
  if (run.value().truncated) {
    result.warnings.emplace_back(
        "fastboot output was truncated; getvar results may be incomplete");
  }
  return result;
}

core::Result<WaitResult> DeviceService::wait_until(const std::string& serial,
                                                   domain::DeviceState target,
                                                   const DevicePredicate& predicate,
                                                   const WaitOptions& options) const {
  if (const auto invalid = validate_wait_options(options)) {
    return *invalid;
  }

  WaitResult result;
  result.serial = serial;
  result.target = target;

  const bool has_deadline = options.timeout.count() > 0;
  const auto start = now_();
  const auto deadline = start + options.timeout;
  int consecutive_failures = 0;

  for (;;) {
    if (has_deadline && now_() >= deadline) {
      return result;
    }

    platform::ProcessOptions observation_process = options.process;
    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        return result;
      }
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (observation_process.timeout.count() <= 0 ||
          observation_process.timeout > remaining_ms) {
        observation_process.timeout = remaining_ms;
      }
    }

    auto observed = list(options.tools, observation_process);
    ++result.polls;
    if (!observed.ok()) {
      if (observed.error().code == core::ErrorCode::Cancelled) {
        return observed.error();
      }
      // A failure caused by the overall deadline is a timeout result, not an
      // observation error, even when it is the fourth consecutive failure.
      if (has_deadline && now_() >= deadline) {
        return result;
      }
      ++consecutive_failures;
      if (consecutive_failures > kMaxConsecutiveObservationFailures) {
        return observed.error();
      }
    } else {
      consecutive_failures = 0;
      result.warnings = std::move(observed.value().warnings);
      result.devices = std::move(observed.value().devices);
      const domain::DeviceGroup* device = domain::find_device(result.devices, serial);
      if (device != nullptr) {
        result.target_device = *device;
      } else {
        result.target_device.reset();
      }
      if (predicate(device)) {
        result.reached = true;
        return result;
      }
    }

    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        return result;
      }
      auto interval = options.poll_interval;
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (interval > remaining_ms) {
        interval = remaining_ms;
      }
      sleep_(interval);
    } else {
      sleep_(options.poll_interval);
    }
  }
}

}  // namespace ft::services
