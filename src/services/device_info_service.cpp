#include "services/device_info_service.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/text.h"
#include "domain/command.h"
#include "domain/device.h"
#include "domain/device_info.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

struct ShellOutput {
  std::vector<std::string> argv;
  platform::ProcessResult result;
};

std::string observation_states(const domain::DeviceGroup& device) {
  std::string states;
  for (const domain::Device& observation : device.observations) {
    if (!states.empty()) {
      states += ", ";
    }
    states += "observed: ";
    states += domain::to_string(observation.transport);
    states += "=";
    states += domain::to_string(observation.state);
    if (!observation.raw_state.empty()) {
      states += " (raw=";
      states += observation.raw_state;
      states += ")";
    }
  }
  return states;
}

core::Result<ShellOutput> run_shell(const platform::Runner& runner,
                                    const domain::ToolPaths& tools,
                                    const std::string& serial,
                                    std::vector<std::string> args,
                                    const platform::ProcessOptions& process) {
  domain::AdbCommandBuilder builder(tools.adb);
  builder.serial(serial);
  const domain::Command command = builder.shell(std::move(args));
  auto result = run_tool(runner, command.argv, process, "adb", "--adb-path");
  if (!result.ok()) {
    return result.error();
  }
  ShellOutput output;
  output.argv = command.argv;
  output.result = result.take();
  return output;
}

template <typename T>
core::Result<T> parse_shell(const ShellOutput& output, core::Result<T> parsed) {
  if (parsed.ok()) {
    return parsed;
  }
  core::Error error = parsed.error();
  replace_with_process_context(error, output.argv, output.result, false);
  return error;
}

std::string warning_text(std::string_view field, const core::Error& error) {
  std::string text(field);
  text += ": ";
  text += error.message;
  if (!error.hint.empty()) {
    text += " (";
    text += error.hint;
    text += ")";
  }
  for (const std::string& item : error.context) {
    text += "\n";
    text += item;
  }
  return text;
}

}  // namespace

DeviceInfoService::DeviceInfoService(platform::Runner runner)
    : runner_(std::move(runner)), device_service_(runner_) {}

core::Result<DeviceInfoResult> DeviceInfoService::collect(
    const std::optional<std::string>& serial, const domain::ToolPaths& tools,
    const platform::ProcessOptions& process) const {
  if (serial.has_value() && !domain::is_valid_serial(*serial)) {
    return core::Error{core::ErrorCode::Usage,
                       "invalid device serial '" + *serial + "'",
                       "use visible ASCII without whitespace"};
  }

  auto selected = device_service_.select(serial, tools, process);
  if (!selected.ok()) {
    return selected.error();
  }
  const domain::DeviceGroup& device = selected.value();
  const std::string states = observation_states(device);
  if (device.state == domain::DeviceState::Unauthorized) {
    return core::Error{core::ErrorCode::Unauthorized,
                       "device '" + device.serial + "' is unauthorized",
                       "authorize USB debugging on the device and retry",
                       {states}};
  }
  if (device.state != domain::DeviceState::AdbDevice ||
      device.find(domain::DeviceTransport::Adb) == nullptr) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + device.serial + "' is in state '" +
                           std::string(domain::to_string(device.state)) +
                           "', not Android ADB 'device' state",
                       "boot the device into Android, enable USB debugging and authorize it",
                       {states}};
  }

  platform::ProcessOptions shell_process = process;
  shell_process.merge_stderr = false;

  DeviceInfoResult output;

  auto getprop_output = run_shell(runner_, tools, device.serial, {"getprop"}, shell_process);
  if (!getprop_output.ok()) {
    return getprop_output.error();
  }
  auto properties =
      parse_shell(getprop_output.value(),
                  domain::parse_getprop(getprop_output.value().result.stdout_text));
  if (!properties.ok()) {
    return properties.error();
  }

  std::optional<domain::DisplayResolution> resolution;
  auto wm_output = run_shell(runner_, tools, device.serial, {"wm", "size"}, shell_process);
  if (!wm_output.ok()) {
    output.warnings.push_back(warning_text("wm size", wm_output.error()));
  } else {
    auto parsed = parse_shell(
        wm_output.value(), domain::parse_wm_size(wm_output.value().result.stdout_text));
    if (!parsed.ok()) {
      output.warnings.push_back(warning_text("wm size", parsed.error()));
    } else {
      resolution = parsed.value();
    }
  }

  std::string kernel_release;
  auto uname_output =
      run_shell(runner_, tools, device.serial, {"uname", "-r"}, shell_process);
  if (!uname_output.ok()) {
    output.warnings.push_back(warning_text("uname -r", uname_output.error()));
  } else {
    kernel_release =
        std::string(core::trim_ascii(uname_output.value().result.stdout_text));
  }

  std::string selinux_state;
  auto enforce_output =
      run_shell(runner_, tools, device.serial, {"getenforce"}, shell_process);
  if (!enforce_output.ok()) {
    output.warnings.push_back(warning_text("getenforce", enforce_output.error()));
  } else {
    selinux_state =
        std::string(core::trim_ascii(enforce_output.value().result.stdout_text));
  }

  output.info = domain::build_device_info(properties.value(), resolution, kernel_release,
                                          selinux_state);
  return output;
}

}  // namespace ft::services
