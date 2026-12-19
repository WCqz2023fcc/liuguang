#include "services/device_enumerator.h"

#include <set>
#include <string>
#include <utility>

#include "core/error.h"
#include "core/text.h"
#include "domain/output_parser.h"

namespace ft::services {
namespace {

core::Result<platform::ProcessResult> run_tool(const platform::Runner& runner,
                                               const std::vector<std::string>& argv,
                                               const platform::ProcessOptions& options,
                                               const std::string& tool,
                                               const std::string& path_option) {
  platform::ProcessResult result = runner(argv, options);
  if (result.error != platform::ProcessError::None) {
    switch (result.error) {
      case platform::ProcessError::None:
        break;
      case platform::ProcessError::EmptyArgv:
        return core::Error{core::ExitCode::Internal, tool + ": command line is empty",
                           std::move(result.detail)};
      case platform::ProcessError::ToolNotFound:
        return core::Error{core::ExitCode::ToolNotFound,
                           tool + " is not available; install platform-tools or pass " +
                               path_option,
                           std::move(result.detail)};
      case platform::ProcessError::SpawnFailed:
        return core::Error{core::ExitCode::General, "failed to start " + tool,
                           std::move(result.detail)};
      case platform::ProcessError::Timeout:
        return core::Error{core::ExitCode::Timeout, tool + " timed out",
                           std::move(result.detail)};
      case platform::ProcessError::Cancelled:
        return core::Error{core::ExitCode::Cancelled, tool + " was cancelled",
                           std::move(result.detail)};
      case platform::ProcessError::IoError:
      case platform::ProcessError::WaitFailed:
        return core::Error{core::ExitCode::IoError, tool + " process I/O failed",
                           std::move(result.detail)};
    }
  }

  if (result.exit_code != 0) {
    std::string detail = !result.stderr_text.empty() ? core::tail_output(result.stderr_text)
                                                     : core::tail_output(result.stdout_text);
    return core::Error{core::ExitCode::General,
                       tool + " exited with status " + std::to_string(result.exit_code),
                       std::move(detail)};
  }
  return result;
}

}  // namespace

DeviceEnumerator::DeviceEnumerator(platform::Runner runner) : runner_(std::move(runner)) {}

core::Result<DeviceEnumeration> DeviceEnumerator::enumerate(
    const domain::ToolPaths& tools, const platform::ProcessOptions& options) const {
  DeviceEnumeration output;
  std::set<std::string> adb_serials;

  {
    domain::AdbCommandBuilder builder(tools.adb);
    const domain::Command command = builder.devices_l();
    auto run = run_tool(runner_, command.argv, options, "adb", "--adb-path");
    if (!run.ok()) {
      return run.error();
    }
    if (run.value().truncated) {
      output.warnings.emplace_back("adb output was truncated; the device list may be incomplete");
    }
    auto parsed = domain::parse_adb_devices(run.value().stdout_text);
    if (!parsed.ok()) {
      return parsed.error();
    }
    for (const auto& device : parsed.value().devices) {
      adb_serials.insert(device.serial);
    }
    output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                           parsed.value().warnings.end());
    for (auto& device : parsed.value().devices) {
      output.devices.push_back(std::move(device));
    }
  }

  {
    domain::FastbootCommandBuilder builder(tools.fastboot);
    const domain::Command command = builder.devices_l();
    auto run = run_tool(runner_, command.argv, options, "fastboot", "--fastboot-path");
    if (!run.ok()) {
      return run.error();
    }
    if (run.value().truncated) {
      output.warnings.emplace_back(
          "fastboot output was truncated; the device list may be incomplete");
    }
    auto parsed = domain::parse_fastboot_devices(run.value().stdout_text);
    if (!parsed.ok()) {
      return parsed.error();
    }
    output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                           parsed.value().warnings.end());
    for (auto& device : parsed.value().devices) {
      if (adb_serials.count(device.serial) != 0) {
        output.warnings.push_back("serial '" + device.serial +
                                  "' is reported by both adb and fastboot");
      }
      output.devices.push_back(std::move(device));
    }
  }

  return output;
}

}  // namespace ft::services
