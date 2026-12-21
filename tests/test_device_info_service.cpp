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
#include "services/device_info_service.h"
#include "test_util.h"

using namespace ft;
using namespace std::chrono_literals;

namespace {

enum class ShellKind { Getprop, WmSize, Uname, Getenforce };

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
  if (has_arg(argv, "getprop")) {
    return ShellKind::Getprop;
  }
  if (has_arg(argv, "wm")) {
    return ShellKind::WmSize;
  }
  if (has_arg(argv, "uname")) {
    return ShellKind::Uname;
  }
  return ShellKind::Getenforce;
}

class InfoRunner {
 public:
  InfoRunner() {
    adb_devices_ = "List of devices attached\nSER123\tdevice\n";
    fastboot_devices_ = "";
    outputs_[ShellKind::Getprop] =
        ok_result(read_fixture("device_info_getprop_alioth.txt"));
    outputs_[ShellKind::WmSize] =
        ok_result(read_fixture("device_info_wm_size_alioth.txt"));
    outputs_[ShellKind::Uname] = ok_result("4.19.157-perf-g92c089fc2d37\n");
    outputs_[ShellKind::Getenforce] = ok_result("Enforcing\n");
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

TEST(DeviceInfoService, CollectsRealAliothDetails) {
  InfoRunner runner;
  services::DeviceInfoService service(runner.fn());
  domain::ToolPaths tools;
  platform::ProcessOptions process;
  process.timeout = 7s;
  process.merge_stderr = true;

  const auto result = service.collect(std::string("SER123"), tools, process);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().warnings.empty());
  const domain::DeviceInfo& info = result.value().info;
  EXPECT_EQ(info.brand, "Redmi");
  EXPECT_EQ(info.android_version, "13");
  EXPECT_EQ(info.cpu_model, "SM8250");
  EXPECT_EQ(info.cpu_arch, "arm64-v8a");
  ASSERT_TRUE(info.resolution.has_value());
  EXPECT_EQ(info.resolution->width, 1080);
  EXPECT_EQ(info.resolution->height, 2400);
  ASSERT_TRUE(info.unlocked.has_value());
  EXPECT_TRUE(*info.unlocked);
  EXPECT_EQ(info.current_slot, "b");
  EXPECT_EQ(info.kernel_version, "4.19.157-perf-g92c089fc2d37");
  EXPECT_EQ(info.model, "M2012K11AC");
  EXPECT_EQ(info.codename, "alioth");
  EXPECT_EQ(info.build, "V816.0.10.0.TKHCNXM");
  EXPECT_EQ(info.build_date, "2025-10-29 11:14:48 UTC");
  EXPECT_EQ(info.selinux, "Enforcing");
  EXPECT_EQ(info.bootloader, "unlocked");

  const auto shell_calls = runner.shell_calls();
  ASSERT_EQ(shell_calls.size(), 4U);
  EXPECT_EQ(shell_args(shell_calls[0]), (std::vector<std::string>{"getprop"}));
  EXPECT_EQ(shell_args(shell_calls[1]), (std::vector<std::string>{"wm", "size"}));
  EXPECT_EQ(shell_args(shell_calls[2]), (std::vector<std::string>{"uname", "-r"}));
  EXPECT_EQ(shell_args(shell_calls[3]), (std::vector<std::string>{"getenforce"}));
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

TEST(DeviceInfoService, SelectsSingleAdbDeviceWithoutSerial) {
  InfoRunner runner;
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::nullopt, domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().info.codename, "alioth");
}

TEST(DeviceInfoService, KeepsPartialDetailsWhenOptionalCommandsFail) {
  InfoRunner runner;
  runner.set_shell_result(ShellKind::WmSize,
                          failed_exit(1, "wm: not found\n"));
  runner.set_shell_result(ShellKind::Uname,
                          failed_exit(1, "uname: not found\n"));
  runner.set_shell_result(ShellKind::Getenforce,
                          failed_exit(1, "getenforce: not found\n"));
  services::DeviceInfoService service(runner.fn());

  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().info.resolution.has_value());
  EXPECT_EQ(result.value().info.kernel_version, "4.19");
  EXPECT_TRUE(result.value().info.selinux.empty());
  EXPECT_EQ(result.value().info.brand, "Redmi");
  EXPECT_EQ(result.value().info.current_slot, "b");
  ASSERT_EQ(result.value().warnings.size(), 3U);
  EXPECT_NE(result.value().warnings[0].find("wm size"), std::string::npos);
  EXPECT_NE(result.value().warnings[1].find("uname -r"), std::string::npos);
  EXPECT_NE(result.value().warnings[2].find("getenforce"), std::string::npos);
  EXPECT_EQ(runner.shell_calls().size(), 4U);
}

TEST(DeviceInfoService, TurnsOptionalParseFailuresIntoWarnings) {
  InfoRunner runner;
  runner.set_shell_result(ShellKind::WmSize,
                          ok_result("Physical size: not-a-size\n"));
  services::DeviceInfoService service(runner.fn());

  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().info.resolution.has_value());
  ASSERT_EQ(result.value().warnings.size(), 1U);
  EXPECT_NE(result.value().warnings[0].find("wm size"), std::string::npos);
  EXPECT_NE(result.value().warnings[0].find("stdout"), std::string::npos);
}

TEST(DeviceInfoService, FailsWhenGetpropFails) {
  InfoRunner runner;
  runner.set_shell_result(ShellKind::Getprop,
                          failed_exit(1, "getprop: unavailable\n"));
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_TRUE(error_context_contains(result.error(), "getprop: unavailable"));
  EXPECT_EQ(runner.shell_calls().size(), 1U);
}

TEST(DeviceInfoService, FailsWhenGetpropOutputIsUnusable) {
  InfoRunner runner;
  runner.set_shell_result(ShellKind::Getprop, ok_result("not getprop\n"));
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::string("SER123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_TRUE(error_context_contains(result.error(), "command:"));
  EXPECT_TRUE(error_context_contains(result.error(), "stdout:"));
  EXPECT_EQ(runner.shell_calls().size(), 1U);
}

TEST(DeviceInfoService, RejectsMultipleDevicesWithoutSerial) {
  InfoRunner runner;
  runner.set_adb_devices(
      "List of devices attached\nSER123\tdevice\nSER456\tdevice\n");
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::nullopt, domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::MultipleDevices);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceInfoService, RejectsFastbootDevice) {
  InfoRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  runner.set_fastboot_devices("FB123\tfastboot\n");
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::string("FB123"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
  EXPECT_NE(result.error().message.find("not Android ADB"), std::string::npos);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceInfoService, RejectsUnauthorizedDevice) {
  InfoRunner runner;
  runner.set_adb_devices("List of devices attached\nUNAUTH\tunauthorized\n");
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::string("UNAUTH"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Unauthorized);
  EXPECT_TRUE(runner.shell_calls().empty());
}

TEST(DeviceInfoService, RejectsInvalidSerialBeforeToolsRun) {
  InfoRunner runner;
  services::DeviceInfoService service(runner.fn());
  const auto result = service.collect(std::string("bad serial"), domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_TRUE(runner.calls().empty());
}

}  // namespace
