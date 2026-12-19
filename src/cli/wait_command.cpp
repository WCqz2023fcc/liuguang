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

std::string last_observation_detail(const services::WaitResult& result) {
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
    print_error(core::Error{core::ExitCode::Usage, "--serial must not be empty", ""});
    return core::exit_code_value(core::ExitCode::Usage);
  }
  if (options.timeout < std::chrono::milliseconds::zero()) {
    print_error(core::Error{core::ExitCode::Usage, "timeout must not be negative", ""});
    return core::exit_code_value(core::ExitCode::Usage);
  }
  if (options.poll_interval < std::chrono::milliseconds{100}) {
    print_error(core::Error{core::ExitCode::Usage,
                            "poll interval must be at least 100 ms", ""});
    return core::exit_code_value(core::ExitCode::Usage);
  }

  const auto target = parse_wait_target(options.target);
  if (!target) {
    print_error(core::Error{core::ExitCode::Usage,
                            "invalid target state '" + options.target +
                                "'; expected one of: " + std::string(kWaitTargets),
                            ""});
    return core::exit_code_value(core::ExitCode::Usage);
  }
  if (*target == domain::DeviceState::Fastbootd) {
    print_error(core::Error{core::ExitCode::Usage,
                            "target 'fastbootd' is not observable from adb/fastboot devices yet",
                            "wait for 'fastboot' for now; fastbootd detection needs getvar"});
    return core::exit_code_value(core::ExitCode::Usage);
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
    print_error(selected.error());
    return core::exit_code_value(selected.error().code);
  }

  services::WaitOptions wait_options;
  wait_options.tools = options.tools;
  wait_options.process = process;
  wait_options.timeout = options.timeout;
  wait_options.poll_interval = options.poll_interval;

  auto waited = service.wait_for(selected.value().serial, *target, wait_options);
  if (!waited.ok()) {
    print_error(waited.error());
    return core::exit_code_value(waited.error().code);
  }

  const services::WaitResult& result = waited.value();
  print_wait_result(result, options.json);
  if (result.reached) {
    return 0;
  }

  print_error(core::Error{core::ExitCode::Timeout,
                          "timed out waiting for device '" + result.serial + "' to reach '" +
                              std::string(domain::to_string(*target)) + "'",
                          last_observation_detail(result)});
  return core::exit_code_value(core::ExitCode::Timeout);
}

}  // namespace ft::cli
