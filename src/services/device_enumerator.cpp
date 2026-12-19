#include "services/device_enumerator.h"

#include <exception>
#include <future>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "core/error.h"
#include "core/text.h"
#include "domain/output_parser.h"

namespace ft::services {
namespace {

void append_output_tail(std::string& detail, std::string_view label, std::string_view text) {
  if (text.empty()) {
    return;
  }
  const std::string tail = core::tail_output(text);
  if (tail.empty()) {
    return;
  }
  if (!detail.empty()) {
    detail.push_back('\n');
  }
  detail += label;
  detail += ":\n";
  detail += tail;
}

std::string error_detail(const platform::ProcessResult& result) {
  std::string detail = result.detail;
  append_output_tail(detail, "stdout", result.stdout_text);
  append_output_tail(detail, "stderr", result.stderr_text);
  return detail;
}

core::Result<platform::ProcessResult> run_tool(const platform::Runner& runner,
                                               const std::vector<std::string>& argv,
                                               const platform::ProcessOptions& options,
                                               const std::string& tool,
                                               const std::string& path_option) {
  platform::ProcessResult result = runner(argv, options);
  if (result.error != platform::ProcessError::None) {
    const std::string detail = error_detail(result);
    switch (result.error) {
      case platform::ProcessError::None:
        break;
      case platform::ProcessError::EmptyArgv:
        return core::Error{core::ExitCode::Internal, tool + ": command line is empty", detail};
      case platform::ProcessError::ToolNotFound:
        return core::Error{core::ExitCode::ToolNotFound,
                           tool + " is not available; install platform-tools or pass " +
                               path_option,
                           detail};
      case platform::ProcessError::SpawnFailed:
        return core::Error{core::ExitCode::General, "failed to start " + tool, detail};
      case platform::ProcessError::Timeout:
        return core::Error{core::ExitCode::Timeout, tool + " timed out", detail};
      case platform::ProcessError::Cancelled:
        return core::Error{core::ExitCode::Cancelled, tool + " was cancelled", detail};
      case platform::ProcessError::IoError:
      case platform::ProcessError::WaitFailed:
        return core::Error{core::ExitCode::IoError, tool + " process I/O failed", detail};
    }
  }

  if (result.exit_code != 0) {
    return core::Error{core::ExitCode::General,
                       tool + " exited with status " + std::to_string(result.exit_code),
                       error_detail(result)};
  }
  return result;
}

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
    return parsed.error();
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
    return parsed.error();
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
      !adb_result.ok() && adb_result.error().code == core::ExitCode::Cancelled;
  const bool fastboot_cancelled =
      !fastboot_result.ok() && fastboot_result.error().code == core::ExitCode::Cancelled;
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
    return core::Error{core::ExitCode::Internal, "device observation failed", error.what()};
  }
}

}  // namespace ft::services
