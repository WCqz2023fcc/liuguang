#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "platform/process.h"
#include "services/device_metrics_service.h"
#include "test_util.h"

using namespace ft;
using namespace std::chrono_literals;

namespace {

enum class ShellKind { Storage, Memory, Battery, Cpu };

platform::ProcessResult ok_result(std::string out = {}) {
  platform::ProcessResult result;
  result.error = platform::ProcessError::None;
  result.exit_code = 0;
  result.stdout_text = std::move(out);
  return result;
}

platform::ProcessResult failed_exit(int status, std::string stderr_text = {}) {
  platform::ProcessResult result;
  result.error = platform::ProcessError::None;
  result.exit_code = status;
  result.stderr_text = std::move(stderr_text);
  return result;
}

bool has_arg(const std::vector<std::string>& argv, std::string_view value) {
  return std::find(argv.begin(), argv.end(), value) != argv.end();
}

ShellKind classify_shell(const std::vector<std::string>& argv) {
  if (has_arg(argv, "df")) {
    return ShellKind::Storage;
  }
  if (has_arg(argv, "cat")) {
    return ShellKind::Memory;
  }
  if (has_arg(argv, "dumpsys")) {
    return ShellKind::Battery;
  }
  return ShellKind::Cpu;
}

class MetricsRunner {
 public:
  MetricsRunner() {
    adb_devices_ = "List of devices attached\nSER123\tdevice\n";
    fastboot_devices_ = "";
    outputs_[ShellKind::Storage] = ok_result(read_fixture("device_metrics_df.txt"));
    outputs_[ShellKind::Memory] = ok_result(read_fixture("device_metrics_meminfo.txt"));
    outputs_[ShellKind::Battery] = ok_result(read_fixture("device_metrics_battery.txt"));
    outputs_[ShellKind::Cpu] = ok_result(read_fixture("device_metrics_cpu.txt"));
  }

  void set_adb_devices(std::string output) { adb_devices_ = std::move(output); }
  void set_fastboot_devices(std::string output) { fastboot_devices_ = std::move(output); }
  void set_shell_result(ShellKind kind, platform::ProcessResult result) {
    outputs_[kind] = std::move(result);
  }

  platform::Runner fn() {
    return [this](const std::vector<std::string>& argv,
                  const platform::ProcessOptions& options) {
      std::lock_guard<std::mutex> lock(mutex_);
      calls_.push_back(argv);
      if (argv.empty()) {
        return ok_result();
      }
      if (argv.front() == "adb" && has_arg(argv, "devices")) {
        return ok_result(adb_devices_);
      }
      if (argv.front() == "fastboot" && has_arg(argv, "devices")) {
        return ok_result(fastboot_devices_);
      }
      if (argv.front() == "adb" && has_arg(argv, "shell")) {
        shell_options_.push_back(options);
        return outputs_.at(classify_shell(argv));
      }
      return ok_result();
    };
  }

  std::vector<std::vector<std::string>> calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }

  std::vector<std::vector<std::string>> shell_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::vector<std::string>> shell;
    for (const auto& argv : calls_) {
      if (argv.size() > 1U && argv.front() == "adb" && has_arg(argv, "shell")) {
        shell.push_back(argv);
      }
    }
    return shell;
  }

  std::vector<platform::ProcessOptions> shell_options() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return shell_options_;
  }

 private:
  mutable std::mutex mutex_;
  std::string adb_devices_;
  std::string fastboot_devices_;
  std::map<ShellKind, platform::ProcessResult> outputs_;
  std::vector<std::vector<std::string>> calls_;
  std::vector<platform::ProcessOptions> shell_options_;
};

std::vector<std::string> shell_args(const std::vector<std::string>& argv) {
  const auto found = std::find(argv.begin(), argv.end(), "shell");
  if (found == argv.end()) {
    return {};
  }
  return std::vector<std::string>(std::next(found), argv.end());
}

TEST(DeviceMetricsService, CollectsAllMetricsForAdbDevice) {
  MetricsRunner runner;
  services::DeviceMetricsService service(runner.fn());
  domain::ToolPaths tools;
  platform::ProcessOptions process;
  process.timeout = 7s;
  process.merge_stderr = true;

  const auto result = service.collect(std::string("SER123"), tools, process);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const domain::DeviceMetrics& metrics = result.value();
  EXPECT_EQ(metrics.serial, "SER123");
  EXPECT_EQ(metrics.storage.used_percent, 50);
  EXPECT_EQ(metrics.memory.used_percent, 36);
  EXPECT_EQ(metrics.battery.percent, 76);
  ASSERT_TRUE(metrics.battery.temperature_c.has_value());
  EXPECT_NEAR(*metrics.battery.temperature_c, 33.9, 1e-9);
  ASSERT_EQ(metrics.cpu_frequencies.size(), 8U);
  EXPECT_EQ(metrics.cpu_frequencies[0].core, 0);
  EXPECT_EQ(metrics.cpu_frequencies[0].current_mhz, 595);
  EXPECT_EQ(metrics.cpu_frequencies[0].percent, 30);

  const auto shell_calls = runner.shell_calls();
  ASSERT_EQ(shell_calls.size(), 4U);
  EXPECT_EQ(shell_args(shell_calls[0]), (std::vector<std::string>{"df", "-k", "/data"}));
  EXPECT_EQ(shell_args(shell_calls[1]), (std::vector<std::string>{"cat", "/proc/meminfo"}));
  EXPECT_EQ(shell_args(shell_calls[2]), (std::vector<std::string>{"dumpsys", "battery"}));
  const auto cpu_args = shell_args(shell_calls[3]);
  ASSERT_EQ(cpu_args.size(), 1U);
  EXPECT_NE(cpu_args[0].find("/sys/devices/system/cpu/"), std::string::npos);
  EXPECT_NE(cpu_args[0].find("scaling_cur_freq"), std::string::npos);
  EXPECT_NE(cpu_args[0].find("cpuinfo_max_freq"), std::string::npos);
  for (const auto& argv : shell_calls) {
    EXPECT_EQ(argv[0], "adb");
    EXPECT_EQ(argv[1], "-s");
    EXPECT_EQ(argv[2], "SER123");
  }
  const auto options = runner.shell_options();
  ASSERT_EQ(options.size(), 4U);
  for (const auto& option : options) {
    EXPECT_EQ(option.timeout, 7s);
    EXPECT_FALSE(option.merge_stderr);
  }
}

TEST(DeviceMetricsService, SelectsSingleAdbDeviceWithoutSerial) {
  MetricsRunner runner;
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::nullopt, domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().serial, "SER123");
}

TEST(DeviceMetricsService, CollectsRealAliothOutputFormats) {
  MetricsRunner runner;
  runner.set_shell_result(ShellKind::Storage,
                          ok_result(read_fixture("device_metrics_df_alioth.txt")));
  runner.set_shell_result(ShellKind::Memory,
                          ok_result(read_fixture("device_metrics_meminfo_alioth.txt")));
  runner.set_shell_result(ShellKind::Battery,
                          ok_result(read_fixture("device_metrics_battery_alioth.txt")));
  runner.set_shell_result(ShellKind::Cpu,
                          ok_result(read_fixture("device_metrics_cpu_alioth.txt")));
  services::DeviceMetricsService service(runner.fn());

  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().storage.used_percent, 14);
  EXPECT_EQ(result.value().memory.used_percent, 29);
  EXPECT_EQ(result.value().battery.percent, 80);
  ASSERT_TRUE(result.value().battery.temperature_c.has_value());
  EXPECT_NEAR(*result.value().battery.temperature_c, 29.0, 1e-9);
  ASSERT_EQ(result.value().cpu_frequencies.size(), 8U);
  EXPECT_EQ(result.value().cpu_frequencies[0].current_mhz, 1805);
  EXPECT_EQ(result.value().cpu_frequencies[7].max_mhz, 3187);
}

TEST(DeviceMetricsService, RejectsMultipleDevicesWithoutSerial) {
  MetricsRunner runner;
  runner.set_adb_devices(
      "List of devices attached\nSER123\tdevice\nSER456\tdevice\n");
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::nullopt, domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::MultipleDevices);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceMetricsService, RejectsFastbootDevice) {
  MetricsRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  runner.set_fastboot_devices("FB123\tfastboot\n");
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::string("FB123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
  EXPECT_NE(result.error().message.find("not Android ADB"), std::string::npos);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceMetricsService, RejectsUnauthorizedDevice) {
  MetricsRunner runner;
  runner.set_adb_devices("List of devices attached\nUNAUTH\tunauthorized\n");
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::string("UNAUTH"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Unauthorized);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceMetricsService, RejectsInvalidSerialBeforeToolsRun) {
  MetricsRunner runner;
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::string("bad serial"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(DeviceMetricsService, RejectsNoDevice) {
  MetricsRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::nullopt, domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NoDevice);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceMetricsService, PropagatesShellFailureWithCommandContext) {
  MetricsRunner runner;
  runner.set_shell_result(ShellKind::Storage,
                          failed_exit(1, "df: /data: No such file or directory\n"));
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_TRUE(result.error().exit_status.has_value());
  EXPECT_EQ(*result.error().exit_status, 1);
  EXPECT_TRUE(error_context_contains(result.error(), "df -k /data"));
  EXPECT_TRUE(error_context_contains(result.error(), "No such file or directory"));
  EXPECT_EQ(runner.shell_calls().size(), 1U);
}

TEST(DeviceMetricsService, WrapsCpuParseFailureWithStreamContext) {
  MetricsRunner runner;
  runner.set_shell_result(ShellKind::Cpu, ok_result("not a cpu table\n"));
  services::DeviceMetricsService service(runner.fn());
  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("line 1"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "command:"));
  EXPECT_TRUE(error_context_contains(result.error(), "stdout:"));
  EXPECT_TRUE(error_context_contains(result.error(), "not a cpu table"));
  EXPECT_EQ(runner.shell_calls().size(), 4U);
}

}  // namespace
