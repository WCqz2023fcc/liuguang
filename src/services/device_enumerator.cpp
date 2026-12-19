#include "services/device_enumerator.h"

#include <exception>
#include <future>
#include <set>
#include <string>
#include <utility>

#include "core/error.h"
#include "domain/output_parser.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

core::Result<DeviceEnumeration> observe_adb(const platform::Runner& runner,
                                            const domain::ToolPaths& tools,
                                            const platform::ProcessOptions& options) {
  const domain::AdbCommandBuilder builder(tools.adb);
  const domain::Command command = builder.devices_l();
  auto run = run_tool(runner, command.argv, options, "adb", "--adb-path");
  if (!run.ok()) {
    return run.error();
  }

  DeviceEnumeration output;
  if (run.value().truncated) {
    output.warnings.emplace_back("adb output was truncated; the device list may be incomplete");
  }
  auto parsed = domain::parse_adb_devices(run.value().stdout_text);
  if (!parsed.ok()) {
    auto error = parsed.error();
    replace_with_process_context(error, command.argv, run.value(), options.merge_stderr);
    return error;
  }
  output.devices = std::move(parsed.value().devices);
  output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                         parsed.value().warnings.end());
  return output;
}

core::Result<DeviceEnumeration> observe_fastboot(const platform::Runner& runner,
                                                 const domain::ToolPaths& tools,
                                                 const platform::ProcessOptions& options) {
  const domain::FastbootCommandBuilder builder(tools.fastboot);
  const domain::Command command = builder.devices_l();
  auto run = run_tool(runner, command.argv, options, "fastboot", "--fastboot-path");
  if (!run.ok()) {
    return run.error();
  }

  DeviceEnumeration output;
  if (run.value().truncated) {
    output.warnings.emplace_back(
        "fastboot output was truncated; the device list may be incomplete");
  }
  auto parsed = domain::parse_fastboot_devices(run.value().stdout_text);
  if (!parsed.ok()) {
    auto error = parsed.error();
    replace_with_process_context(error, command.argv, run.value(), options.merge_stderr);
    return error;
  }
  output.devices = std::move(parsed.value().devices);
  output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                         parsed.value().warnings.end());
  return output;
}

core::Result<DeviceEnumeration> observe_both(const platform::Runner& runner,
                                             const domain::ToolPaths& tools,
                                             const platform::ProcessOptions& options) {
  // Both transports are observed concurrently so a slow/missing tool does not
  // delay the other observation.
  auto adb_future = std::async(std::launch::async, [&runner, tools, options] {
    return observe_adb(runner, tools, options);
  });
  auto fastboot_future = std::async(std::launch::async, [&runner, tools, options] {
    return observe_fastboot(runner, tools, options);
  });

  auto adb_result = adb_future.get();
  auto fastboot_result = fastboot_future.get();

  const bool adb_cancelled =
      !adb_result.ok() && adb_result.error().code == core::ErrorCode::Cancelled;
  const bool fastboot_cancelled =
      !fastboot_result.ok() && fastboot_result.error().code == core::ErrorCode::Cancelled;
  if (adb_cancelled) {
    return adb_result.error();
  }
  if (fastboot_cancelled) {
    return fastboot_result.error();
  }
  if (!adb_result.ok()) {
    return adb_result.error();
  }
  if (!fastboot_result.ok()) {
    return fastboot_result.error();
  }

  DeviceEnumeration output = std::move(adb_result.value());
  std::set<std::string> adb_serials;
  for (const auto& device : output.devices) {
    adb_serials.insert(device.serial);
  }

  DeviceEnumeration fastboot = std::move(fastboot_result.value());
  output.warnings.insert(output.warnings.end(), fastboot.warnings.begin(), fastboot.warnings.end());
  for (auto& device : fastboot.devices) {
    if (adb_serials.count(device.serial) != 0) {
      output.warnings.push_back("serial '" + device.serial +
                                "' is reported by both adb and fastboot");
    }
    output.devices.push_back(std::move(device));
  }
  return output;
}

}  // namespace

DeviceEnumerator::DeviceEnumerator(platform::Runner runner) : runner_(std::move(runner)) {}

core::Result<DeviceEnumeration> DeviceEnumerator::enumerate(
    const domain::ToolPaths& tools, const platform::ProcessOptions& options) const {
  try {
    return observe_both(runner_, tools, options);
  } catch (const std::exception& error) {
    return core::Error{core::ErrorCode::Internal, "device observation failed",
                       "this is an internal error; report it with the command you ran",
                       {std::string("exception: ") + error.what()}};
  }
}

}  // namespace ft::services
