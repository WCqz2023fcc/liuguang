#include "services/device_metrics_service.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "domain/device.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

struct ShellOutput {
  std::vector<std::string> argv;
  platform::ProcessResult result;
};

constexpr std::string_view kCpuFrequencyScript =
    "for d in /sys/devices/system/cpu/cpu*/cpufreq; do "
    "core=${d%/cpufreq}; core=${core##*/}; "
    "cur=$(cat \"$d/scaling_cur_freq\" 2>/dev/null || "
    "cat \"$d/cpuinfo_cur_freq\" 2>/dev/null); "
    "max=$(cat \"$d/cpuinfo_max_freq\" 2>/dev/null || "
    "cat \"$d/scaling_max_freq\" 2>/dev/null); "
    "[ -n \"$cur\" ] && echo \"${core#cpu} $cur ${max:-0}\"; "
    "done";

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
core::Result<T> parse_shell(const ShellOutput& output,
                            core::Result<T> parsed) {
  if (parsed.ok()) {
    return parsed;
  }
  core::Error error = parsed.error();
  replace_with_process_context(error, output.argv, output.result, false);
  return error;
}

}  // namespace

DeviceMetricsService::DeviceMetricsService(platform::Runner runner)
    : runner_(std::move(runner)), device_service_(runner_) {}

core::Result<domain::DeviceMetrics> DeviceMetricsService::collect(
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

  domain::DeviceMetrics metrics;
  metrics.serial = device.serial;

  auto storage_output = run_shell(runner_, tools, device.serial, {"df", "-k", "/data"},
                                  shell_process);
  if (!storage_output.ok()) {
    return storage_output.error();
  }
  auto storage =
      parse_shell(storage_output.value(),
                  domain::parse_df_storage(storage_output.value().result.stdout_text));
  if (!storage.ok()) {
    return storage.error();
  }
  metrics.storage = storage.value();

  auto memory_output =
      run_shell(runner_, tools, device.serial, {"cat", "/proc/meminfo"}, shell_process);
  if (!memory_output.ok()) {
    return memory_output.error();
  }
  auto memory =
      parse_shell(memory_output.value(),
                  domain::parse_meminfo(memory_output.value().result.stdout_text));
  if (!memory.ok()) {
    return memory.error();
  }
  metrics.memory = memory.value();

  auto battery_output =
      run_shell(runner_, tools, device.serial, {"dumpsys", "battery"}, shell_process);
  if (!battery_output.ok()) {
    return battery_output.error();
  }
  auto battery =
      parse_shell(battery_output.value(),
                  domain::parse_battery_dumpsys(battery_output.value().result.stdout_text));
  if (!battery.ok()) {
    return battery.error();
  }
  metrics.battery = battery.value();

  auto cpu_output = run_shell(runner_, tools, device.serial,
                              {std::string(kCpuFrequencyScript)}, shell_process);
  if (!cpu_output.ok()) {
    return cpu_output.error();
  }
  auto cpu = parse_shell(
      cpu_output.value(),
      domain::parse_cpu_frequencies(cpu_output.value().result.stdout_text));
  if (!cpu.ok()) {
    return cpu.error();
  }
  metrics.cpu_frequencies = cpu.take();
  return metrics;
}

}  // namespace ft::services
