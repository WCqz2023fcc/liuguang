#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "platform/process.h"
#include "services/device_service.h"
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

platform::ProcessResult tool_not_found() {
  platform::ProcessResult result;
  result.error = platform::ProcessError::ToolNotFound;
  result.detail = "failed to spawn 'adb': No such file or directory";
  return result;
}

platform::ProcessResult cancelled_result() {
  platform::ProcessResult result;
  result.error = platform::ProcessError::Cancelled;
  result.detail = "cancelled";
  return result;
}

class ScriptedRunner {
 public:
  ScriptedRunner(std::vector<platform::ProcessResult> adb_devices,
                 std::vector<platform::ProcessResult> fastboot_devices)
      : adb_devices_(std::move(adb_devices)),
        fastboot_devices_(std::move(fastboot_devices)) {}

  void set_adb_reboot_results(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    adb_reboot_ = std::move(results);
  }

  void set_fastboot_getvar_results(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    fastboot_getvar_ = std::move(results);
  }

  platform::Runner fn() {
    return [this](const std::vector<std::string>& argv,
                  const platform::ProcessOptions& options) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (argv.empty()) {
        return ok_result();
      }
      const auto has = [&argv](std::string_view token) {
        return std::find(argv.begin(), argv.end(), token) != argv.end();
      };
      if (argv.front() == "adb") {
        adb_timeouts_.push_back(options.timeout);
        if (has("devices")) {
          return next(adb_devices_, adb_devices_calls_);
        }
        if (has("reboot")) {
          adb_reboot_arguments_.push_back(argv);
          return next(adb_reboot_, adb_reboot_calls_);
        }
        return ok_result();
      }
      if (argv.front() == "fastboot") {
        fastboot_timeouts_.push_back(options.timeout);
        if (has("devices")) {
          return next(fastboot_devices_, fastboot_devices_calls_);
        }
        if (has("getvar")) {
          fastboot_getvar_merge_flags_.push_back(options.merge_stderr);
          return next(fastboot_getvar_, fastboot_getvar_calls_);
        }
        return ok_result();
      }
      return ok_result();
    };
  }

  std::size_t adb_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_devices_calls_ + adb_reboot_calls_;
  }

  std::size_t fastboot_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return fastboot_devices_calls_ + fastboot_getvar_calls_;
  }

  std::size_t adb_reboot_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_reboot_calls_;
  }

  std::vector<std::vector<std::string>> adb_reboot_arguments() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_reboot_arguments_;
  }

  std::size_t fastboot_getvar_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return fastboot_getvar_calls_;
  }

  std::vector<std::chrono::milliseconds> adb_timeouts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_timeouts_;
  }

  std::vector<bool> fastboot_getvar_merge_flags() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return fastboot_getvar_merge_flags_;
  }

 private:
  static platform::ProcessResult next(std::vector<platform::ProcessResult>& results,
                                      std::size_t& calls) {
    const std::size_t index = calls++;
    if (results.empty()) {
      return ok_result();
    }
    if (index >= results.size()) {
      return results.back();
    }
    return results[index];
  }

  mutable std::mutex mutex_;
  std::vector<platform::ProcessResult> adb_devices_;
  std::vector<platform::ProcessResult> fastboot_devices_;
  std::vector<platform::ProcessResult> adb_reboot_;
  std::vector<platform::ProcessResult> fastboot_getvar_;
  std::vector<std::vector<std::string>> adb_reboot_arguments_;
  std::vector<std::chrono::milliseconds> adb_timeouts_;
  std::vector<std::chrono::milliseconds> fastboot_timeouts_;
  std::vector<bool> fastboot_getvar_merge_flags_;
  std::size_t adb_devices_calls_ = 0;
  std::size_t adb_reboot_calls_ = 0;
  std::size_t fastboot_devices_calls_ = 0;
  std::size_t fastboot_getvar_calls_ = 0;
};

struct FakeClock {
  std::chrono::steady_clock::time_point now{};
  std::vector<std::chrono::milliseconds> sleeps;
};

services::DeviceService make_service(ScriptedRunner& runner, FakeClock& clock) {
  return services::DeviceService(
      runner.fn(), [&clock] { return clock.now; },
      [&clock](std::chrono::milliseconds duration) {
        clock.sleeps.push_back(duration);
        clock.now += duration;
      });
}

services::WaitOptions make_wait(std::chrono::milliseconds timeout,
                                std::chrono::milliseconds poll_interval) {
  services::WaitOptions options;
  options.timeout = timeout;
  options.poll_interval = poll_interval;
  return options;
}

services::ModeWaitOptions make_mode_wait(std::chrono::milliseconds timeout,
                                         std::chrono::milliseconds poll_interval) {
  services::ModeWaitOptions options;
  options.wait = make_wait(timeout, poll_interval);
  return options;
}

}  // namespace

TEST(DeviceService, ListDeduplicatesCrossTransportWarnings) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nDUP\tdevice\n")},
      {ok_result("DUP\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.list({}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().devices.size(), 1u);
  ASSERT_EQ(result.value().warnings.size(), 1u);
  EXPECT_NE(result.value().warnings[0].find("DUP"), std::string::npos);
}

TEST(DeviceService, WaitForReturnsWhenTargetAlreadyReached) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(1000ms, 500ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_TRUE(waited.reached);
  EXPECT_EQ(waited.polls, 1u);
  EXPECT_TRUE(clock.sleeps.empty());
  ASSERT_TRUE(waited.target_device.has_value());
  EXPECT_EQ(waited.target_device->state, domain::DeviceState::Fastboot);
  EXPECT_TRUE(waited.warnings.empty());
}

TEST(DeviceService, WaitForPollsUntilTargetReached) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(2000ms, 500ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 2u);
  ASSERT_EQ(clock.sleeps.size(), 1u);
  EXPECT_EQ(clock.sleeps[0].count(), 500);
}

TEST(DeviceService, WaitForTimeoutReturnsLastObservation) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(600ms, 500ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_FALSE(waited.reached);
  EXPECT_EQ(waited.serial, "SERIAL");
  EXPECT_EQ(waited.target, domain::DeviceState::Fastboot);
  EXPECT_EQ(waited.polls, 2u);
  ASSERT_TRUE(waited.target_device.has_value());
  EXPECT_EQ(waited.target_device->state, domain::DeviceState::AdbDevice);
  ASSERT_EQ(clock.sleeps.size(), 2u);
  EXPECT_EQ(clock.sleeps[0].count(), 500);
  EXPECT_EQ(clock.sleeps[1].count(), 100);
  const auto timeouts = runner.adb_timeouts();
  ASSERT_EQ(timeouts.size(), 2u);
  EXPECT_EQ(timeouts[0].count(), 600);
  EXPECT_EQ(timeouts[1].count(), 100);
}

TEST(DeviceService, WaitForReturnsTimeoutWhenDeadlineCutsOffFourthFailure) {
  FakeClock clock;
  std::mutex mutex;
  int adb_calls = 0;
  std::vector<std::chrono::milliseconds> adb_timeouts;
  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions& options) {
    if (argv.front() == "fastboot") {
      return ok_result("");
    }
    std::lock_guard<std::mutex> lock(mutex);
    ++adb_calls;
    adb_timeouts.push_back(options.timeout);
    if (adb_calls <= 3) {
      return tool_not_found();
    }
    // The fourth observation is cut off by the overall deadline.
    clock.now += std::chrono::milliseconds{50};
    platform::ProcessResult result;
    result.error = platform::ProcessError::Timeout;
    result.detail = "timed out after 50 ms";
    return result;
  };

  auto service = services::DeviceService(
      runner, [&clock] { return clock.now; },
      [&clock](std::chrono::milliseconds duration) {
        clock.sleeps.push_back(duration);
        clock.now += duration;
      });

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(350ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().reached);
  EXPECT_EQ(result.value().polls, 4u);
  ASSERT_EQ(adb_timeouts.size(), 4u);
  EXPECT_EQ(adb_timeouts[0].count(), 350);
  EXPECT_EQ(adb_timeouts[1].count(), 250);
  EXPECT_EQ(adb_timeouts[2].count(), 150);
  EXPECT_EQ(adb_timeouts[3].count(), 50);
}

TEST(DeviceService, WaitForDoesNotMatchConflictingTransports) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(200ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().reached);
  EXPECT_EQ(result.value().polls, 2u);
  ASSERT_TRUE(result.value().target_device.has_value());
  EXPECT_EQ(result.value().target_device->state, domain::DeviceState::Unknown);
  ASSERT_FALSE(result.value().warnings.empty());
}

TEST(DeviceService, WaitForReturnsOriginalErrorAfterFourConsecutiveFailures) {
  ScriptedRunner runner({tool_not_found()}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(5000ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ToolNotFound);
  EXPECT_NE(result.error().message.find("adb is not available"), std::string::npos);
  EXPECT_EQ(runner.adb_calls(), 4u);
  EXPECT_EQ(runner.fastboot_calls(), 4u);
  EXPECT_EQ(clock.sleeps.size(), 3u);
}

TEST(DeviceService, WaitForResetsFailureCounterAfterSuccessfulObservation) {
  ScriptedRunner runner(
      {tool_not_found(), tool_not_found(),
       ok_result("List of devices attached\n"), tool_not_found(), tool_not_found(),
       tool_not_found(), ok_result("List of devices attached\n")},
      {ok_result(""), ok_result(""), ok_result(""), ok_result(""), ok_result(""),
       ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(5000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 7u);
}

TEST(DeviceService, WaitForReturnsCancelledWithoutRetrying) {
  platform::ProcessResult cancelled;
  cancelled.error = platform::ProcessError::Cancelled;
  cancelled.detail = "cancelled";
  ScriptedRunner runner({cancelled}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(5000ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_EQ(runner.adb_calls(), 1u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForReturnsCancelledWhenOnlyFastbootIsCancelled) {
  ScriptedRunner runner({tool_not_found()}, {cancelled_result()});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                                 make_wait(5000ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_EQ(runner.adb_calls(), 1u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForRejectsPollIntervalBelowMinimum) {
  ScriptedRunner runner({ok_result("List of devices attached\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result =
      service.wait_for("SERIAL", domain::DeviceState::Fastboot, make_wait(1000ms, 50ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_NE(result.error().message.find("100"), std::string::npos);
  EXPECT_EQ(runner.adb_calls(), 0u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForRejectsNegativeTimeout) {
  ScriptedRunner runner({ok_result("List of devices attached\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result =
      service.wait_for("SERIAL", domain::DeviceState::Fastboot, make_wait(-1ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
}

TEST(DeviceService, RejectsInvalidSerialBeforeRunningTools) {
  ScriptedRunner runner({}, {});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto waited =
      service.wait_for("bad serial", domain::DeviceState::Fastboot, make_wait(1000ms, 100ms));
  ASSERT_FALSE(waited.ok());
  EXPECT_EQ(waited.error().code, core::ErrorCode::Usage);

  auto entered = service.enter_fastboot("bad serial", make_wait(1000ms, 100ms));
  ASSERT_FALSE(entered.ok());
  EXPECT_EQ(entered.error().code, core::ErrorCode::Usage);

  auto getvar = service.getvar(std::string("bad serial"), "all", {}, {});
  ASSERT_FALSE(getvar.ok());
  EXPECT_EQ(getvar.error().code, core::ErrorCode::Usage);

  EXPECT_EQ(runner.adb_calls(), 0u);
  EXPECT_EQ(runner.fastboot_calls(), 0u);
}

TEST(DeviceService, WaitForRejectsTimeoutAndPollIntervalOverflow) {
  ScriptedRunner runner({ok_result("List of devices attached\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto timeout =
      service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                       make_wait(services::kMaxWaitTimeout + 1ms, 100ms));
  ASSERT_FALSE(timeout.ok());
  EXPECT_EQ(timeout.error().code, core::ErrorCode::Usage);
  EXPECT_EQ(runner.adb_calls(), 0u);

  auto poll = service.wait_for("SERIAL", domain::DeviceState::Fastboot,
                               make_wait(1000ms, services::kMaxWaitTimeout + 1ms));
  ASSERT_FALSE(poll.ok());
  EXPECT_EQ(poll.error().code, core::ErrorCode::Usage);
  EXPECT_EQ(runner.adb_calls(), 0u);
}

TEST(DeviceService, EnterFastbootRequiresAdbGoneAndFastbootPresent) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n"), ok_result("List of devices attached\n")},
      {ok_result(""), ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(2000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 2u);
  EXPECT_EQ(result.value().target, domain::DeviceState::Fastboot);
  ASSERT_TRUE(result.value().target_device.has_value());
  EXPECT_EQ(result.value().target_device->state, domain::DeviceState::Fastboot);
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
}

TEST(DeviceService, EnterFastbootWaitsWhileBothTransportsReportSerial) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result("SERIAL\tfastboot\n"), ok_result("SERIAL\tfastboot\n"),
       ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(1000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 2u);
  ASSERT_EQ(clock.sleeps.size(), 1u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
  EXPECT_EQ(runner.adb_reboot_calls(), 0u);
}

TEST(DeviceService, EnterFastbootTimesOutWhenOnlyAdbDisappears) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(300ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().reached);
  EXPECT_EQ(result.value().polls, 3u);
  EXPECT_FALSE(result.value().target_device.has_value());
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
}

TEST(DeviceService, EnterFastbootSkipsRebootWhenAlreadyInFastboot) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(1000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 1u);
  EXPECT_EQ(runner.adb_reboot_calls(), 0u);
}

TEST(DeviceService, EnterFastbootReturnsRebootFailureWithoutWaiting) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  auto failed_reboot = ok_result("");
  failed_reboot.exit_code = 1;
  failed_reboot.stderr_text = "adb: reboot failed\n";
  runner.set_adb_reboot_results({failed_reboot});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(2000ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
  EXPECT_EQ(runner.adb_calls(), 2u);
  EXPECT_EQ(runner.fastboot_calls(), 1u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, GetvarSelectsFastbootRunsMergedAndParses) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  runner.set_fastboot_getvar_results(
      {ok_result("(bootloader) current-slot: a\nFinished. Total time: 0.001s\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.getvar(std::nullopt, "current-slot", {}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().serial, "SERIAL");
  EXPECT_EQ(result.value().variable, "current-slot");
  ASSERT_EQ(result.value().entries.size(), 1u);
  EXPECT_EQ(result.value().entries[0].key, "current-slot");
  EXPECT_EQ(result.value().entries[0].value, "a");
  EXPECT_EQ(runner.fastboot_getvar_calls(), 1u);
  const auto merge_flags = runner.fastboot_getvar_merge_flags();
  ASSERT_EQ(merge_flags.size(), 1u);
  EXPECT_TRUE(merge_flags[0]);
}

TEST(DeviceService, GetvarAllowsFastbootdState) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastbootd\n")});
  runner.set_fastboot_getvar_results({ok_result("(bootloader) is-userspace: yes\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.getvar(std::nullopt, "is-userspace", {}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().entries.size(), 1u);
  EXPECT_EQ(result.value().entries[0].value, "yes");
}

TEST(DeviceService, GetvarRequiresFastbootState) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.getvar(std::nullopt, "all", {}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
  EXPECT_EQ(runner.fastboot_getvar_calls(), 0u);
}

TEST(DeviceService, GetvarMapsUnauthorizedState) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tunauthorized\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.getvar(std::nullopt, "all", {}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Unauthorized);
}

TEST(DeviceService, GetvarMapsNoDeviceAndMultipleDevices) {
  {
    ScriptedRunner runner({ok_result("List of devices attached\n")}, {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto result = service.getvar(std::nullopt, "all", {}, {});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::NoDevice);
  }
  {
    ScriptedRunner runner(
        {ok_result("List of devices attached\nA\tdevice\nB\tdevice\n")}, {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto result = service.getvar(std::nullopt, "all", {}, {});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::MultipleDevices);
  }
}

TEST(DeviceService, GetvarFailureAndParserErrorIncludeMergedOutput) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  auto failed = ok_result("fastboot: error: device busy\n");
  failed.exit_code = 1;
  runner.set_fastboot_getvar_results({failed});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto failure = service.getvar(std::nullopt, "all", {}, {});
  ASSERT_FALSE(failure.ok());
  EXPECT_EQ(failure.error().code, core::ErrorCode::NonZeroExit);
  ASSERT_TRUE(failure.error().exit_status.has_value());
  EXPECT_EQ(*failure.error().exit_status, 1);
  EXPECT_TRUE(error_context_contains(failure.error(), "merged stdout+stderr"));
  EXPECT_TRUE(error_context_contains(failure.error(), "device busy"));

  ScriptedRunner parser_runner({ok_result("List of devices attached\n")},
                               {ok_result("SERIAL\tfastboot\n")});
  parser_runner.set_fastboot_getvar_results({ok_result("noise without colon\n")});
  FakeClock parser_clock;
  auto parser_service = make_service(parser_runner, parser_clock);
  auto parse_error = parser_service.getvar(std::nullopt, "all", {}, {});
  ASSERT_FALSE(parse_error.ok());
  EXPECT_EQ(parse_error.error().code, core::ErrorCode::ParseError);
  EXPECT_TRUE(error_context_contains(parse_error.error(), "merged stdout+stderr"));
  EXPECT_TRUE(error_context_contains(parse_error.error(), "noise without colon"));
}

TEST(DeviceService, GetvarRejectsInvalidVariableBeforeSelection) {
  ScriptedRunner runner({}, {});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.getvar(std::nullopt, "bad variable", {}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_EQ(runner.adb_calls(), 0u);
  EXPECT_EQ(runner.fastboot_calls(), 0u);
}

TEST(DeviceService, SelectUsesGroupedDevices) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nA\tdevice\nB\toffline\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto multiple = service.select(std::nullopt, {}, {});
  ASSERT_FALSE(multiple.ok());
  EXPECT_EQ(multiple.error().code, core::ErrorCode::MultipleDevices);

  auto selected = service.select(std::string("B"), {}, {});
  ASSERT_TRUE(selected.ok()) << selected.error().message;
  EXPECT_EQ(selected.value().serial, "B");
  EXPECT_EQ(selected.value().state, domain::DeviceState::Offline);
}

TEST(DeviceService, WaitForModeReachesFastbootImmediately) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(1000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_TRUE(waited.reached);
  EXPECT_FALSE(waited.serial_changed);
  EXPECT_TRUE(waited.changed_serial.empty());
  EXPECT_FALSE(waited.timed_out);
  EXPECT_EQ(waited.serial, "SERIAL");
  EXPECT_EQ(waited.mode, services::DeviceWaitMode::Fastboot);
  EXPECT_EQ(waited.polls, 1u);
  ASSERT_TRUE(waited.device.has_value());
  EXPECT_EQ(waited.device->state, domain::DeviceState::Fastboot);
  ASSERT_EQ(waited.devices.size(), 1u);
  EXPECT_TRUE(waited.warnings.empty());
  EXPECT_TRUE(clock.sleeps.empty());
  EXPECT_EQ(runner.adb_reboot_calls(), 0u);
}

TEST(DeviceService, WaitForModeAcceptsFastbootdForFastbootMode) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastbootd\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(1000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 1u);
  ASSERT_TRUE(result.value().device.has_value());
  EXPECT_EQ(result.value().device->state, domain::DeviceState::Fastbootd);
}

TEST(DeviceService, WaitForModeAdbMatchesAllAdbSideStates) {
  for (const char* token : {"device", "recovery", "sideload", "unauthorized", "offline",
                            "authorizing"}) {
    ScriptedRunner runner(
        {ok_result(std::string("List of devices attached\nSERIAL\t") + token + "\n")},
        {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);

    auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Adb,
                                        make_mode_wait(500ms, 100ms));
    ASSERT_TRUE(result.ok()) << token << ": " << result.error().message;
    EXPECT_TRUE(result.value().reached) << token;
    EXPECT_EQ(result.value().polls, 1u) << token;
    ASSERT_TRUE(result.value().device.has_value()) << token;
  }
}

TEST(DeviceService, WaitForModeAdbMatchesGroupWithAdbTransport) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Adb,
                                      make_mode_wait(500ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 1u);
  ASSERT_TRUE(result.value().device.has_value());
  EXPECT_EQ(result.value().device->state, domain::DeviceState::Unknown);
  ASSERT_FALSE(result.value().warnings.empty());
}

TEST(DeviceService, WaitForModeAnyMatchesReadyStatesOnly) {
  {
    ScriptedRunner runner({ok_result("List of devices attached\n")},
                          {ok_result("SERIAL\tfastboot\n")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Any,
                                        make_mode_wait(500ms, 100ms));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_TRUE(result.value().reached);
    EXPECT_EQ(result.value().mode, services::DeviceWaitMode::Any);
  }
  {
    ScriptedRunner runner(
        {ok_result("List of devices attached\nSERIAL\trecovery\n")}, {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Any,
                                        make_mode_wait(500ms, 100ms));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_TRUE(result.value().reached);
  }
  {
    ScriptedRunner runner(
        {ok_result("List of devices attached\nSERIAL\tunauthorized\n")},
        {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Any,
                                        make_mode_wait(250ms, 100ms));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_FALSE(result.value().reached);
    EXPECT_TRUE(result.value().timed_out);
    EXPECT_EQ(result.value().polls, 3u);
    ASSERT_TRUE(result.value().device.has_value());
    EXPECT_EQ(result.value().device->state, domain::DeviceState::Unauthorized);
  }
}

TEST(DeviceService, WaitForModeAutoEntersFastbootFromAdbOnce) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result(""), ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(2000ms, 100ms);
  options.auto_enter_fastboot = true;

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_FALSE(result.value().timed_out);
  EXPECT_EQ(result.value().polls, 3u);
  ASSERT_TRUE(result.value().device.has_value());
  EXPECT_EQ(result.value().device->state, domain::DeviceState::Fastboot);
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
  const auto reboot_arguments = runner.adb_reboot_arguments();
  ASSERT_EQ(reboot_arguments.size(), 1u);
  EXPECT_EQ(reboot_arguments[0],
            (std::vector<std::string>{"adb", "-s", "SERIAL", "reboot", "bootloader"}));
  ASSERT_EQ(clock.sleeps.size(), 2u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
  EXPECT_EQ(clock.sleeps[1].count(), 100);
}

TEST(DeviceService, WaitForModeAutoEnterSkipsUnauthorizedAndOfflineTargets) {
  for (const char* token : {"unauthorized", "offline", "authorizing"}) {
    ScriptedRunner runner(
        {ok_result(std::string("List of devices attached\nSERIAL\t") + token + "\n")},
        {ok_result("")});
    FakeClock clock;
    auto service = make_service(runner, clock);
    auto options = make_mode_wait(250ms, 100ms);
    options.auto_enter_fastboot = true;

    auto result =
        service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
    ASSERT_TRUE(result.ok()) << token << ": " << result.error().message;
    EXPECT_FALSE(result.value().reached) << token;
    EXPECT_TRUE(result.value().timed_out) << token;
    EXPECT_EQ(result.value().polls, 3u) << token;
    EXPECT_EQ(runner.adb_reboot_calls(), 0u) << token;
    ASSERT_TRUE(result.value().device.has_value()) << token;
  }
}

TEST(DeviceService, WaitForModeAutoEnterDoesNotRunWhenAlreadyFastboot) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(1000ms, 100ms);
  options.auto_enter_fastboot = true;

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(runner.adb_reboot_calls(), 0u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModeAutoEnterReturnsRebootFailure) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  auto failed_reboot = ok_result("");
  failed_reboot.exit_code = 1;
  failed_reboot.stderr_text = "adb: reboot failed\n";
  runner.set_adb_reboot_results({failed_reboot});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(2000ms, 100ms);
  options.auto_enter_fastboot = true;

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModePollsWhileWrongModeIsPresent) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(250ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_FALSE(waited.reached);
  EXPECT_TRUE(waited.timed_out);
  EXPECT_FALSE(waited.serial_changed);
  EXPECT_EQ(waited.polls, 3u);
  ASSERT_TRUE(waited.device.has_value());
  EXPECT_EQ(waited.device->state, domain::DeviceState::AdbDevice);
  ASSERT_EQ(waited.devices.size(), 1u);
  ASSERT_EQ(clock.sleeps.size(), 3u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
  EXPECT_EQ(clock.sleeps[1].count(), 100);
  EXPECT_EQ(clock.sleeps[2].count(), 50);
}

TEST(DeviceService, WaitForModeTimesOutWithEmptyDeviceList) {
  ScriptedRunner runner({ok_result("List of devices attached\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(250ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_FALSE(waited.reached);
  EXPECT_TRUE(waited.timed_out);
  EXPECT_FALSE(waited.serial_changed);
  EXPECT_EQ(waited.polls, 3u);
  EXPECT_TRUE(waited.devices.empty());
  EXPECT_FALSE(waited.device.has_value());
  EXPECT_TRUE(waited.warnings.empty());
  ASSERT_EQ(clock.sleeps.size(), 3u);
  EXPECT_EQ(clock.sleeps[2].count(), 50);
}

TEST(DeviceService, WaitForModeReturnsSerialChangeImmediatelyWithObservation) {
  ScriptedRunner runner({ok_result("List of devices attached\nOTHER\tdevice\n")},
                        {ok_result("OTHER\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(5000ms, 100ms);
  options.require_leave = true;
  options.previous_state_token = "fastboot";

  auto result =
      service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_FALSE(waited.reached);
  EXPECT_TRUE(waited.serial_changed);
  EXPECT_EQ(waited.changed_serial, "OTHER");
  EXPECT_FALSE(waited.timed_out);
  EXPECT_EQ(waited.serial, "SERIAL");
  EXPECT_EQ(waited.polls, 1u);
  EXPECT_FALSE(waited.device.has_value());
  ASSERT_EQ(waited.devices.size(), 1u);
  EXPECT_EQ(waited.devices[0].serial, "OTHER");
  ASSERT_FALSE(waited.warnings.empty());
  EXPECT_NE(waited.warnings[0].find("OTHER"), std::string::npos);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModeSerialChangePicksDeterministicSerial) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nZULU\tdevice\nALPHA\tdevice\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(5000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().serial_changed);
  EXPECT_EQ(result.value().changed_serial, "ALPHA");
  ASSERT_EQ(result.value().devices.size(), 2u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModeCancellationStopsBeforeObservation) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(5000ms, 100ms);
  options.cancelled = [] { return true; };

  auto result =
      service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_EQ(runner.adb_calls(), 0u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModeChecksCancellationEveryLoop) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n"),
                         ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result(""), ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(5000ms, 100ms);
  int checks = 0;
  options.cancelled = [&checks] { return checks++ >= 1; };

  auto result =
      service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_EQ(runner.adb_calls(), 1u);
  ASSERT_EQ(clock.sleeps.size(), 1u);
}

TEST(DeviceService, WaitForModeReturnsOriginalErrorAfterFourConsecutiveFailures) {
  ScriptedRunner runner({tool_not_found()}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(5000ms, 100ms));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ToolNotFound);
  EXPECT_NE(result.error().message.find("adb is not available"), std::string::npos);
  EXPECT_EQ(runner.adb_calls(), 4u);
  EXPECT_EQ(runner.fastboot_calls(), 4u);
  ASSERT_EQ(clock.sleeps.size(), 3u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
}

TEST(DeviceService, WaitForModeReturnsTimeoutWhenDeadlineCutsOffFourthFailure) {
  FakeClock clock;
  std::mutex mutex;
  int adb_calls = 0;
  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions&) {
    if (argv.front() == "fastboot") {
      return ok_result("");
    }
    std::lock_guard<std::mutex> lock(mutex);
    ++adb_calls;
    if (adb_calls <= 3) {
      return tool_not_found();
    }
    // The fourth observation is cut off by the overall deadline.
    clock.now += std::chrono::milliseconds{50};
    platform::ProcessResult result;
    result.error = platform::ProcessError::Timeout;
    result.detail = "timed out after 50 ms";
    return result;
  };

  auto service = services::DeviceService(
      runner, [&clock] { return clock.now; },
      [&clock](std::chrono::milliseconds duration) {
        clock.sleeps.push_back(duration);
        clock.now += duration;
      });

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot,
                                      make_mode_wait(350ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().reached);
  EXPECT_TRUE(result.value().timed_out);
  EXPECT_EQ(result.value().polls, 4u);
}

TEST(DeviceService, WaitForModeRejectsInvalidArgumentsBeforeRunningTools) {
  ScriptedRunner runner({}, {});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto bad_serial =
      service.wait_for_mode("bad serial", services::DeviceWaitMode::Adb,
                            make_mode_wait(1000ms, 100ms));
  ASSERT_FALSE(bad_serial.ok());
  EXPECT_EQ(bad_serial.error().code, core::ErrorCode::Usage);

  auto bad_poll =
      service.wait_for_mode("SERIAL", services::DeviceWaitMode::Adb,
                            make_mode_wait(1000ms, 50ms));
  ASSERT_FALSE(bad_poll.ok());
  EXPECT_EQ(bad_poll.error().code, core::ErrorCode::Usage);

  auto bad_timeout =
      service.wait_for_mode("SERIAL", services::DeviceWaitMode::Adb,
                            make_mode_wait(-1ms, 100ms));
  ASSERT_FALSE(bad_timeout.ok());
  EXPECT_EQ(bad_timeout.error().code, core::ErrorCode::Usage);

  services::ModeWaitOptions auto_options;
  auto_options.auto_enter_fastboot = true;
  auto bad_serial_auto =
      service.wait_for_mode("bad serial", services::DeviceWaitMode::Fastboot, auto_options);
  ASSERT_FALSE(bad_serial_auto.ok());
  EXPECT_EQ(bad_serial_auto.error().code, core::ErrorCode::Usage);
  EXPECT_EQ(runner.adb_calls(), 0u);
  EXPECT_EQ(runner.fastboot_calls(), 0u);
}

TEST(DeviceService, WaitForModeRequireLeaveKeepsPollingWhenTargetAlreadyMatches) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(250ms, 100ms);
  options.require_leave = true;
  options.previous_state_token = "fastboot";

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_FALSE(waited.reached);
  EXPECT_TRUE(waited.timed_out);
  EXPECT_FALSE(waited.serial_changed);
  EXPECT_EQ(waited.polls, 3u);
  ASSERT_TRUE(waited.device.has_value());
  EXPECT_EQ(waited.device->state, domain::DeviceState::Fastboot);
  ASSERT_EQ(clock.sleeps.size(), 3u);
  EXPECT_EQ(clock.sleeps[2].count(), 50);
}

TEST(DeviceService, WaitForModeRequireLeaveAcceptsAfterAbsence) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(1000ms, 100ms);
  options.require_leave = true;
  options.previous_state_token = "fastboot";

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_FALSE(result.value().timed_out);
  EXPECT_EQ(result.value().polls, 2u);
  ASSERT_EQ(clock.sleeps.size(), 1u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
}

TEST(DeviceService, WaitForModeRequireLeaveAcceptsAfterStateTokenChange) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n"), ok_result("SERIAL\tfastbootd\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(1000ms, 100ms);
  options.require_leave = true;
  options.previous_state_token = "fastboot";

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& waited = result.value();
  EXPECT_TRUE(waited.reached);
  EXPECT_FALSE(waited.timed_out);
  EXPECT_EQ(waited.polls, 2u);
  ASSERT_TRUE(waited.device.has_value());
  EXPECT_EQ(waited.device->state, domain::DeviceState::Fastbootd);
  ASSERT_EQ(clock.sleeps.size(), 1u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
}

TEST(DeviceService, WaitForModeRequireLeaveTimesOutWhenTargetNeverLeaves) {
  ScriptedRunner runner({ok_result("List of devices attached\nSERIAL\tdevice\n")},
                        {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(250ms, 100ms);
  options.require_leave = true;
  options.previous_state_token = "device";

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Adb, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_FALSE(result.value().reached);
  EXPECT_TRUE(result.value().timed_out);
  EXPECT_FALSE(result.value().serial_changed);
  EXPECT_EQ(result.value().polls, 3u);
  ASSERT_TRUE(result.value().device.has_value());
  EXPECT_EQ(result.value().device->state, domain::DeviceState::AdbDevice);
  ASSERT_EQ(clock.sleeps.size(), 3u);
  EXPECT_EQ(clock.sleeps[2].count(), 50);
}

TEST(DeviceService, WaitForModeRequireLeaveWithEmptyPreviousTokenAcceptsMatch) {
  ScriptedRunner runner({ok_result("List of devices attached\n")},
                        {ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(1000ms, 100ms);
  options.require_leave = true;

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 1u);
  EXPECT_TRUE(clock.sleeps.empty());
}

TEST(DeviceService, WaitForModeAutoEnterInteractsWithRequireLeave) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result(""), ok_result(""), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);
  auto options = make_mode_wait(2000ms, 100ms);
  options.auto_enter_fastboot = true;
  options.require_leave = true;
  options.previous_state_token = "device";

  auto result = service.wait_for_mode("SERIAL", services::DeviceWaitMode::Fastboot, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_FALSE(result.value().timed_out);
  EXPECT_EQ(result.value().polls, 3u);
  EXPECT_EQ(runner.adb_reboot_calls(), 1u);
  ASSERT_EQ(clock.sleeps.size(), 2u);
}
