#include <gtest/gtest.h>

#include <chrono>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/error.h"
#include "platform/process.h"
#include "services/device_service.h"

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
  ScriptedRunner(std::vector<platform::ProcessResult> adb,
                 std::vector<platform::ProcessResult> fastboot)
      : adb_(std::move(adb)), fastboot_(std::move(fastboot)) {}

  platform::Runner fn() {
    return [this](const std::vector<std::string>& argv,
                  const platform::ProcessOptions& options) {
      std::lock_guard<std::mutex> lock(mutex_);
      const bool is_adb = argv.front() == "adb";
      auto& results = is_adb ? adb_ : fastboot_;
      auto& calls = is_adb ? adb_calls_ : fastboot_calls_;
      auto& timeouts = is_adb ? adb_timeouts_ : fastboot_timeouts_;
      timeouts.push_back(options.timeout);
      const std::size_t index = calls++;
      if (results.empty()) {
        return ok_result();
      }
      if (index >= results.size()) {
        return results.back();
      }
      return results[index];
    };
  }

  std::size_t adb_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_calls_;
  }

  std::size_t fastboot_calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return fastboot_calls_;
  }

  std::vector<std::chrono::milliseconds> adb_timeouts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return adb_timeouts_;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<platform::ProcessResult> adb_;
  std::vector<platform::ProcessResult> fastboot_;
  std::vector<std::chrono::milliseconds> adb_timeouts_;
  std::vector<std::chrono::milliseconds> fastboot_timeouts_;
  std::size_t adb_calls_ = 0;
  std::size_t fastboot_calls_ = 0;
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
  EXPECT_EQ(result.error().code, core::ExitCode::ToolNotFound);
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
  EXPECT_EQ(result.error().code, core::ExitCode::Cancelled);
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
  EXPECT_EQ(result.error().code, core::ExitCode::Cancelled);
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
  EXPECT_EQ(result.error().code, core::ExitCode::Usage);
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
  EXPECT_EQ(result.error().code, core::ExitCode::Usage);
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
  EXPECT_EQ(result.value().polls, 3u);
  EXPECT_EQ(result.value().target, domain::DeviceState::Fastboot);
  ASSERT_TRUE(result.value().target_device.has_value());
  EXPECT_EQ(result.value().target_device->state, domain::DeviceState::Fastboot);
}

TEST(DeviceService, EnterFastbootWaitsWhileBothTransportsReportSerial) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nSERIAL\tdevice\n"),
       ok_result("List of devices attached\n")},
      {ok_result("SERIAL\tfastboot\n"), ok_result("SERIAL\tfastboot\n")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto result = service.enter_fastboot("SERIAL", make_wait(1000ms, 100ms));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().reached);
  EXPECT_EQ(result.value().polls, 2u);
  ASSERT_EQ(clock.sleeps.size(), 1u);
  EXPECT_EQ(clock.sleeps[0].count(), 100);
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
}

TEST(DeviceService, SelectUsesGroupedDevices) {
  ScriptedRunner runner(
      {ok_result("List of devices attached\nA\tdevice\nB\toffline\n")}, {ok_result("")});
  FakeClock clock;
  auto service = make_service(runner, clock);

  auto multiple = service.select(std::nullopt, {}, {});
  ASSERT_FALSE(multiple.ok());
  EXPECT_EQ(multiple.error().code, core::ExitCode::MultipleDevices);

  auto selected = service.select(std::string("B"), {}, {});
  ASSERT_TRUE(selected.ok()) << selected.error().message;
  EXPECT_EQ(selected.value().serial, "B");
  EXPECT_EQ(selected.value().state, domain::DeviceState::Offline);
}
