#include "cli/wait_command.h"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "cli/output.h"
#include "core/error.h"
#include "domain/device.h"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::cli {
namespace {

constexpr std::string_view kWaitTargets =
    "device, fastboot (alias bootloader), recovery, sideload, offline, unauthorized, "
    "authorizing, host";

std::optional<domain::DeviceState> parse_wait_target(std::string_view name) {
  const auto state = domain::device_state_from_token(name);
  if (state == domain::DeviceState::Unknown) {
    return std::nullopt;
  }
  return state;
}

std::string last_observation_context(const services::WaitResult& result) {
  if (!result.target_device) {
    return "device was not present in the last observation";
  }
  std::string detail = "last observation:";
  for (const auto& observation : result.target_device->observations) {
    detail += " ";
    detail += domain::to_string(observation.transport);
    detail += ":";
    detail += domain::to_string(observation.state);
  }
  return detail;
}

}  // namespace

int run_wait(const WaitCommandOptions& options) {
  if (options.serial.has_value() && options.serial->empty()) {
    print_error(core::Error{core::ErrorCode::Usage, "--serial must not be empty",
                            "provide a valid device serial"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }
  if (options.timeout < std::chrono::milliseconds::zero()) {
    print_error(core::Error{core::ErrorCode::Usage, "timeout must not be negative",
                            "use 0 for no timeout or a positive number of milliseconds"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }
  if (options.timeout > services::kMaxWaitTimeout) {
    print_error(core::Error{core::ErrorCode::Usage, "timeout is too large",
                            "use 0 for no timeout or at most 30 days"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }
  if (options.poll_interval < services::kMinPollInterval) {
    print_error(core::Error{core::ErrorCode::Usage,
                            "poll interval must be at least 100 ms",
                            "increase --poll-interval-ms"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }
  if (options.poll_interval > services::kMaxWaitTimeout) {
    print_error(core::Error{core::ErrorCode::Usage, "poll interval is too large",
                            "use at most 30 days"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }

  const auto target = parse_wait_target(options.target);
  if (!target) {
    print_error(core::Error{core::ErrorCode::Usage,
                            "invalid target state '" + options.target +
                                "'; expected one of: " + std::string(kWaitTargets),
                            "run 'ft wait --help' for supported states"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }
  if (*target == domain::DeviceState::Fastbootd) {
    print_error(core::Error{core::ErrorCode::Usage,
                            "target 'fastbootd' is not observable from adb/fastboot devices yet",
                            "use 'ft getvar is-userspace' to check fastbootd manually"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }

  if (options.dry_run) {
    domain::AdbCommandBuilder adb(options.tools.adb);
    domain::FastbootCommandBuilder fastboot(options.tools.fastboot);
    print_dry_run({adb.devices_l(), fastboot.devices_l()}, options.json);
    return 0;
  }

  platform::ProcessOptions process;
  process.timeout = std::chrono::seconds(10);

  services::DeviceService service;
  auto selected = service.select(options.serial, options.tools, process);
  if (!selected.ok()) {
    print_error(selected.error(), options.json);
    return core::exit_code_value(selected.error().code);
  }

  services::WaitOptions wait_options;
  wait_options.tools = options.tools;
  wait_options.process = process;
  wait_options.timeout = options.timeout;
  wait_options.poll_interval = options.poll_interval;

  auto waited = service.wait_for(selected.value().serial, *target, wait_options);
  if (!waited.ok()) {
    print_error(waited.error(), options.json);
    return core::exit_code_value(waited.error().code);
  }

  const services::WaitResult& result = waited.value();
  if (result.reached) {
    print_wait_result(result, options.json);
    return 0;
  }

  const core::Error timeout_error{core::ErrorCode::Timeout,
                                  "timed out waiting for device '" + result.serial +
                                      "' to reach '" +
                                      std::string(domain::to_string(*target)) + "'",
                                  "check that the device is connected and reaches the target "
                                  "state, or increase --timeout-ms",
                                  {last_observation_context(result)}};
  if (options.json) {
    print_wait_result(result, true, &timeout_error);
  } else {
    print_wait_result(result, false);
    print_error(timeout_error, false);
  }
  return core::exit_code_value(timeout_error.code);
}

}  // namespace ft::cli
