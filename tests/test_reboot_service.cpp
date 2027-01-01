#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "platform/process.h"
#include "services/reboot_service.h"
#include "test_util.h"

using namespace ft;
using namespace std::chrono_literals;

namespace {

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

bool has_arg(const std::vector<std::string>& argv, std::string_view token) {
  return std::find(argv.begin(), argv.end(), token) != argv.end();
}

class RebootRunner {
 public:
  RebootRunner() : adb_devices_("List of devices attached\nSERIAL\tdevice\n") {}

  void set_adb_devices(std::string output) { adb_devices_ = std::move(output); }
  void set_fastboot_devices(std::string output) { fastboot_devices_ = std::move(output); }
  void set_adb_reboot_result(platform::ProcessResult result) {
    adb_reboot_ = std::move(result);
  }
  void set_fastboot_reboot_result(platform::ProcessResult result) {
    fastboot_reboot_ = std::move(result);
  }

  platform::Runner fn() {
    return [this](const std::vector<std::string>& argv,
                  const platform::ProcessOptions& options) {
      std::lock_guard<std::mutex> lock(mutex_);
      calls_.push_back(argv);
      options_.push_back(options);
      if (argv.empty()) {
        return ok_result();
      }
      if (argv.front() == "adb" && has_arg(argv, "devices")) {
        return ok_result(adb_devices_);
      }
      if (argv.front() == "fastboot" && has_arg(argv, "devices")) {
        return ok_result(fastboot_devices_);
      }
      if (argv.front() == "adb" && has_arg(argv, "reboot")) {
        return adb_reboot_;
      }
      if (argv.front() == "fastboot" && has_arg(argv, "reboot")) {
        return fastboot_reboot_;
      }
      return ok_result();
    };
  }

  std::vector<std::vector<std::string>> calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }

  std::vector<std::vector<std::string>> reboot_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::vector<std::string>> reboot;
    for (const auto& argv : calls_) {
      if (has_arg(argv, "reboot")) {
        reboot.push_back(argv);
      }
    }
    return reboot;
  }

  std::vector<platform::ProcessOptions> reboot_options() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<platform::ProcessOptions> options;
    for (std::size_t index = 0; index < calls_.size(); ++index) {
      if (has_arg(calls_[index], "reboot")) {
        options.push_back(options_[index]);
      }
    }
    return options;
  }

  std::vector<platform::ProcessOptions> device_options() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<platform::ProcessOptions> options;
    for (std::size_t index = 0; index < calls_.size(); ++index) {
      if (has_arg(calls_[index], "devices")) {
        options.push_back(options_[index]);
      }
    }
    return options;
  }

 private:
  mutable std::mutex mutex_;
  std::string adb_devices_;
  std::string fastboot_devices_;
  platform::ProcessResult adb_reboot_ = ok_result();
  platform::ProcessResult fastboot_reboot_ = ok_result();
  std::vector<std::vector<std::string>> calls_;
  std::vector<platform::ProcessOptions> options_;
};

services::OperationProcessOptions processes() {
  services::OperationProcessOptions options;
  options.observe.timeout = 9s;
  options.execute.timeout = 0ms;
  return options;
}

services::RebootRequest confirmed_request(std::optional<std::string> serial,
                                          domain::RebootTarget target,
                                          const std::string& token_serial) {
  services::RebootRequest request;
  request.serial = std::move(serial);
  request.target = target;
  request.confirmed = true;
  request.confirmation_token = services::reboot_confirmation_token(token_serial, target);
  return request;
}

}  // namespace

TEST(RebootService, UnconfirmedAndTokenlessRequestsStartNoProcesses) {
  RebootRunner runner;
  services::RebootService service(runner.fn());

  services::RebootRequest request;
  request.serial = "SERIAL";
  request.target = domain::RebootTarget::System;
  auto result = service.reboot(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.calls().empty());

  request.confirmed = true;
  request.confirmation_token.clear();
  result = service.reboot(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(RebootService, PrepareSystemFromAdbBuildsCommandWithoutRunningIt) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  platform::ProcessOptions observe;
  observe.timeout = 7s;

  services::RebootRequest request;
  request.serial = "SERIAL";
  request.target = domain::RebootTarget::System;
  const auto result = service.prepare_reboot(request, {}, observe);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().device.serial, "SERIAL");
  EXPECT_EQ(result.value().device.state, domain::DeviceState::AdbDevice);
  EXPECT_EQ(result.value().command.argv,
            (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot"}));
  EXPECT_FALSE(result.value().command.risk_note.empty());
  EXPECT_TRUE(runner.reboot_calls().empty());

  const auto device_options = runner.device_options();
  ASSERT_EQ(device_options.size(), 2U);
  for (const auto& option : device_options) {
    EXPECT_EQ(option.timeout, 7s);
  }
}

TEST(RebootService, PrepareUsesSelectedSerialWhenNoSerialGiven) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  services::RebootRequest request;
  request.target = domain::RebootTarget::Recovery;

  const auto result = service.prepare_reboot(request, {}, processes().observe);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().device.serial, "SERIAL");
  EXPECT_EQ(result.value().command.argv,
            (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot", "recovery"}));
}

TEST(RebootService, PrepareRecoveryAndBootloaderCommands) {
  const std::vector<std::pair<domain::RebootTarget, std::string>> cases{
      {domain::RebootTarget::Recovery, "recovery"},
      {domain::RebootTarget::Bootloader, "bootloader"}};
  for (const auto& [target, mode] : cases) {
    RebootRunner runner;
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "SERIAL";
    request.target = target;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().command.argv,
              (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot", mode}));
    EXPECT_FALSE(result.value().command.risk_note.empty());
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
}

TEST(RebootService, FastbootdFromFastbootRunsFastbootRebootFastboot) {
  RebootRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  runner.set_fastboot_devices("SERIAL\tfastboot\n");
  services::RebootService service(runner.fn());
  const auto request =
      confirmed_request("SERIAL", domain::RebootTarget::Fastbootd, "SERIAL");

  const auto result = service.reboot(request, {}, processes());
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto reboots = runner.reboot_calls();
  ASSERT_EQ(reboots.size(), 1U);
  EXPECT_EQ(reboots[0], (std::vector<std::string>{"fastboot", "-s", "SERIAL", "reboot",
                                                  "fastboot"}));
  const auto reboot_options = runner.reboot_options();
  ASSERT_EQ(reboot_options.size(), 1U);
  EXPECT_EQ(reboot_options[0].timeout, 0ms);
  const auto device_options = runner.device_options();
  ASSERT_FALSE(device_options.empty());
  for (const auto& option : device_options) {
    EXPECT_EQ(option.timeout, 9s);
  }
}

TEST(RebootService, FastbootdAllowsFastbootdState) {
  RebootRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  runner.set_fastboot_devices("SERIAL\tfastbootd\n");
  services::RebootService service(runner.fn());
  services::RebootRequest request;
  request.serial = "SERIAL";
  request.target = domain::RebootTarget::Fastbootd;

  const auto result = service.prepare_reboot(request, {}, processes().observe);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().command.argv,
            (std::vector<std::string>{"fastboot", "-s", "SERIAL", "reboot", "fastboot"}));
}

TEST(RebootService, FastbootdFromAdbUsesAdbRebootFastboot) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  const auto request =
      confirmed_request("SERIAL", domain::RebootTarget::Fastbootd, "SERIAL");

  const auto result = service.reboot(request, {}, processes());
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto reboots = runner.reboot_calls();
  ASSERT_EQ(reboots.size(), 1U);
  EXPECT_EQ(reboots[0], (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot",
                                                  "fastboot"}));
}

TEST(RebootService, FastbootModeTargetsUseFastbootCommands) {
  const std::vector<std::pair<domain::RebootTarget, std::vector<std::string>>> cases{
      {domain::RebootTarget::System, {"fastboot", "-s", "SERIAL", "reboot"}},
      {domain::RebootTarget::Recovery,
       {"fastboot", "-s", "SERIAL", "reboot", "recovery"}},
      {domain::RebootTarget::Bootloader,
       {"fastboot", "-s", "SERIAL", "reboot", "bootloader"}},
      {domain::RebootTarget::Fastbootd,
       {"fastboot", "-s", "SERIAL", "reboot", "fastboot"}},
  };
  for (const auto& [target, expected] : cases) {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\n");
    runner.set_fastboot_devices("SERIAL\tfastboot\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "SERIAL";
    request.target = target;

    const auto result =
        service.prepare_reboot(request, {}, processes().observe);
    ASSERT_TRUE(result.ok()) << domain::to_string(target) << ": "
                             << result.error().message;
    EXPECT_EQ(result.value().mode, domain::RebootMode::Fastboot);
    EXPECT_EQ(result.value().command.argv, expected);
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
}

TEST(RebootService, FastbootSystemRebootExecutesPlainFastbootReboot) {
  RebootRunner runner;
  runner.set_adb_devices("List of devices attached\n");
  runner.set_fastboot_devices("SERIAL\tfastboot\n");
  services::RebootService service(runner.fn());
  const auto request =
      confirmed_request("SERIAL", domain::RebootTarget::System, "SERIAL");

  const auto result = service.reboot(request, {}, processes());
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto reboots = runner.reboot_calls();
  ASSERT_EQ(reboots.size(), 1U);
  EXPECT_EQ(reboots[0], (std::vector<std::string>{"fastboot", "-s", "SERIAL", "reboot"}));
}

TEST(RebootService, AdbTargetsAcceptRecoveryAndSideloadStates) {
  for (const std::string state : {"recovery", "sideload"}) {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\nSERIAL\t" + state + "\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "SERIAL";
    request.target = domain::RebootTarget::Bootloader;

    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_TRUE(result.ok()) << state << ": " << result.error().message;
    EXPECT_EQ(result.value().command.argv,
              (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot", "bootloader"}));
  }
}

TEST(RebootService, RejectsUnauthorizedAndOfflineStates) {
  {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\nSERIAL\tunauthorized\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "SERIAL";
    request.target = domain::RebootTarget::System;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::Unauthorized);
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
  {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\nSERIAL\toffline\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "SERIAL";
    request.target = domain::RebootTarget::Recovery;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
    EXPECT_NE(result.error().message.find("offline"), std::string::npos);
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
}

TEST(RebootService, RejectsMissingAndMultipleDevices) {
  {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\nA\tdevice\nB\tdevice\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.target = domain::RebootTarget::System;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::MultipleDevices);
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
  {
    RebootRunner runner;
    runner.set_adb_devices("List of devices attached\n");
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.target = domain::RebootTarget::System;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::NoDevice);
  }
  {
    RebootRunner runner;
    services::RebootService service(runner.fn());
    services::RebootRequest request;
    request.serial = "OTHER";
    request.target = domain::RebootTarget::System;
    const auto result = service.prepare_reboot(request, {}, processes().observe);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::DeviceNotFound);
    EXPECT_TRUE(runner.reboot_calls().empty());
  }
}

TEST(RebootService, RejectsInvalidSerialBeforeRunningTools) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  services::RebootRequest request;
  request.serial = "bad serial";
  request.target = domain::RebootTarget::System;
  const auto result = service.prepare_reboot(request, {}, processes().observe);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(RebootService, EdlIsRejectedWithoutRunningTools) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  services::RebootRequest request;
  request.serial = "SERIAL";
  request.target = domain::RebootTarget::Edl;
  auto prepared = service.prepare_reboot(request, {}, processes().observe);
  ASSERT_FALSE(prepared.ok());
  EXPECT_EQ(prepared.error().code, core::ErrorCode::Usage);
  EXPECT_NE(prepared.error().message.find("EDL"), std::string::npos);
  EXPECT_TRUE(runner.calls().empty());

  request.confirmed = true;
  request.confirmation_token = services::reboot_confirmation_token("SERIAL", request.target);
  auto result = service.reboot(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(RebootService, TokenMismatchRefusesBeforeRebootCommand) {
  RebootRunner runner;
  services::RebootService service(runner.fn());
  services::RebootRequest request;
  request.serial = "SERIAL";
  request.target = domain::RebootTarget::System;
  request.confirmed = true;
  request.confirmation_token = "not-a-valid-token";

  const auto result = service.reboot(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_NE(result.error().message.find("confirmation token"), std::string::npos);
  EXPECT_TRUE(runner.reboot_calls().empty());
  EXPECT_FALSE(runner.calls().empty());

  request.confirmation_token =
      services::reboot_confirmation_token("SERIAL", domain::RebootTarget::Recovery);
  const auto wrong_target = service.reboot(request, {}, processes());
  ASSERT_FALSE(wrong_target.ok());
  EXPECT_EQ(wrong_target.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.reboot_calls().empty());
}

TEST(RebootService, TokenBindsSerialAndTarget) {
  const std::string base =
      services::reboot_confirmation_token("SERIAL", domain::RebootTarget::System);
  EXPECT_EQ(base.size(), 64U);
  EXPECT_NE(base, services::reboot_confirmation_token("SERIAL", domain::RebootTarget::Recovery));
  EXPECT_NE(base, services::reboot_confirmation_token("OTHER", domain::RebootTarget::System));
}

TEST(RebootService, RebootFailureReturnsStructuredError) {
  RebootRunner runner;
  runner.set_adb_reboot_result(failed_exit(1, "adb: reboot failed\n"));
  services::RebootService service(runner.fn());
  const auto request =
      confirmed_request("SERIAL", domain::RebootTarget::System, "SERIAL");

  const auto result = service.reboot(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  ASSERT_TRUE(result.error().exit_status.has_value());
  EXPECT_EQ(*result.error().exit_status, 1);
  EXPECT_TRUE(error_context_contains(result.error(), "adb -s SERIAL reboot"));
  EXPECT_TRUE(error_context_contains(result.error(), "adb: reboot failed"));
  EXPECT_EQ(runner.reboot_calls().size(), 1U);
}
