#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/error.h"
#include "platform/process.h"
#include "services/device_enumerator.h"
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

platform::ProcessResult process_error(platform::ProcessError error, std::string detail) {
  platform::ProcessResult result;
  result.error = error;
  result.detail = std::move(detail);
  return result;
}

}  // namespace

TEST(DeviceEnumerator, CombinesAdbAndFastbootResults) {
  std::mutex mutex;
  std::vector<std::vector<std::string>> calls;
  std::atomic<long long> seen_timeout{0};
  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions& options) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      calls.push_back(argv);
    }
    seen_timeout.store(options.timeout.count());
    if (argv.front() == "adb") {
      return ok_result("List of devices attached\nDUP\tdevice\nADBONLY\toffline\n");
    }
    if (argv.front() == "fastboot") {
      return ok_result("DUP\tfastboot\nFBONLY\tfastboot\n");
    }
    return ok_result();
  };

  services::DeviceEnumerator enumerator(runner);
  platform::ProcessOptions options;
  options.timeout = 1234ms;

  auto result = enumerator.enumerate(domain::ToolPaths{}, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& enumerated = result.value();
  ASSERT_EQ(enumerated.devices.size(), 4u);
  EXPECT_EQ(seen_timeout.load(), 1234);
  ASSERT_EQ(calls.size(), 2u);

  const std::vector<std::string> expected_adb{"adb", "devices", "-l"};
  const std::vector<std::string> expected_fastboot{"fastboot", "devices", "-l"};
  bool saw_adb = false;
  bool saw_fastboot = false;
  for (const auto& call : calls) {
    saw_adb = saw_adb || call == expected_adb;
    saw_fastboot = saw_fastboot || call == expected_fastboot;
  }
  EXPECT_TRUE(saw_adb);
  EXPECT_TRUE(saw_fastboot);

  EXPECT_EQ(enumerated.devices[0].transport, domain::DeviceTransport::Adb);
  EXPECT_EQ(enumerated.devices[1].state, domain::DeviceState::Offline);
  EXPECT_EQ(enumerated.devices[2].transport, domain::DeviceTransport::Fastboot);
  EXPECT_EQ(enumerated.devices[2].state, domain::DeviceState::Fastboot);
  EXPECT_EQ(enumerated.devices[3].serial, "FBONLY");

  ASSERT_EQ(enumerated.warnings.size(), 1u);
  EXPECT_NE(enumerated.warnings[0].find("DUP"), std::string::npos);
  EXPECT_NE(enumerated.warnings[0].find("both adb and fastboot"), std::string::npos);
}

TEST(DeviceEnumerator, UsesConfiguredToolPaths) {
  std::mutex mutex;
  std::vector<std::vector<std::string>> calls;
  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions&) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      calls.push_back(argv);
    }
    if (argv.front() == "/custom/adb") {
      return ok_result("List of devices attached\n");
    }
    return ok_result();
  };

  domain::ToolPaths tools;
  tools.adb = "/custom/adb";
  tools.fastboot = "/custom/fastboot";
  services::DeviceEnumerator enumerator(runner);

  auto result = enumerator.enumerate(tools, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(calls.size(), 2u);
  bool saw_adb = false;
  bool saw_fastboot = false;
  for (const auto& call : calls) {
    saw_adb = saw_adb || call.front() == "/custom/adb";
    saw_fastboot = saw_fastboot || call.front() == "/custom/fastboot";
  }
  EXPECT_TRUE(saw_adb);
  EXPECT_TRUE(saw_fastboot);
}

TEST(DeviceEnumerator, RunsAdbAndFastbootConcurrently) {
  std::mutex mutex;
  std::condition_variable cv;
  bool adb_started = false;
  bool fastboot_started = false;
  std::atomic<bool> adb_saw_fastboot{false};
  std::atomic<bool> fastboot_saw_adb{false};

  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions&) {
    if (argv.front() == "fastboot") {
      std::unique_lock<std::mutex> lock(mutex);
      fastboot_started = true;
      cv.notify_all();
      const bool started = cv.wait_for(lock, 2s, [&] { return adb_started; });
      fastboot_saw_adb.store(started);
      return ok_result();
    }
    if (argv.front() == "adb") {
      std::unique_lock<std::mutex> lock(mutex);
      adb_started = true;
      cv.notify_all();
      const bool started = cv.wait_for(lock, 2s, [&] { return fastboot_started; });
      adb_saw_fastboot.store(started);
      return ok_result("List of devices attached\n");
    }
    return ok_result();
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(adb_saw_fastboot.load());
  EXPECT_TRUE(fastboot_saw_adb.load());
}

TEST(DeviceEnumerator, MapsToolNotFound) {
  platform::Runner runner = [](const std::vector<std::string>&,
                               const platform::ProcessOptions&) {
    return process_error(platform::ProcessError::ToolNotFound,
                         "failed to spawn 'adb': No such file or directory; PATH=/usr/bin");
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ToolNotFound);
  EXPECT_NE(result.error().message.find("adb"), std::string::npos);
  EXPECT_NE(result.error().hint.find("--adb-path"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "PATH="));
}

TEST(DeviceEnumerator, MapsNonZeroExitWithOutputTail) {
  platform::Runner runner = [](const std::vector<std::string>&,
                               const platform::ProcessOptions&) {
    platform::ProcessResult result = ok_result();
    result.exit_code = 1;
    result.stdout_text = "adb: stdout detail\n";
    result.stderr_text = "adb: error: cannot connect to daemon\n";
    return result;
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_NE(result.error().message.find("status 1"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "cannot connect to daemon"));
  EXPECT_TRUE(error_context_contains(result.error(), "stdout detail"));
}

TEST(DeviceEnumerator, MapsTimeoutAndPreservesCapturedOutput) {
  platform::Runner runner = [](const std::vector<std::string>&,
                               const platform::ProcessOptions&) {
    platform::ProcessResult result =
        process_error(platform::ProcessError::Timeout, "timed out after 10000 ms");
    result.stdout_text = "partial stdout\n";
    result.stderr_text = "partial stderr\n";
    return result;
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Timeout);
  EXPECT_NE(result.error().message.find("adb timed out"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "10000"));
  EXPECT_TRUE(error_context_contains(result.error(), "partial stdout"));
  EXPECT_TRUE(error_context_contains(result.error(), "partial stderr"));
}

TEST(DeviceEnumerator, MapsCancelledAndPreservesCapturedOutput) {
  platform::Runner runner = [](const std::vector<std::string>&,
                               const platform::ProcessOptions&) {
    platform::ProcessResult result =
        process_error(platform::ProcessError::Cancelled, "cancelled");
    result.stdout_text = "cancelled stdout\n";
    result.stderr_text = "cancelled stderr\n";
    return result;
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_NE(result.error().message.find("adb was cancelled"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "cancelled stdout"));
  EXPECT_TRUE(error_context_contains(result.error(), "cancelled stderr"));
}

TEST(DeviceEnumerator, PropagatesAdbParseError) {
  std::atomic<int> calls{0};
  platform::Runner runner = [&](const std::vector<std::string>& argv,
                                const platform::ProcessOptions&) {
    ++calls;
    if (argv.front() == "adb") {
      return ok_result("not an adb devices output\n");
    }
    return ok_result();
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("List of devices attached"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "not an adb devices output"));
  EXPECT_EQ(calls.load(), 2);
}

TEST(DeviceEnumerator, CancellationTakesPriorityOverAdbError) {
  platform::Runner runner = [](const std::vector<std::string>& argv,
                               const platform::ProcessOptions&) {
    if (argv.front() == "adb") {
      return process_error(platform::ProcessError::ToolNotFound, "adb not found");
    }
    return process_error(platform::ProcessError::Cancelled, "cancelled");
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Cancelled);
  EXPECT_NE(result.error().message.find("fastboot was cancelled"), std::string::npos);
}

TEST(DeviceEnumerator, ConvertsRunnerExceptionToInternalError) {
  platform::Runner runner = [](const std::vector<std::string>&,
                               const platform::ProcessOptions&) -> platform::ProcessResult {
    throw std::runtime_error("runner exploded");
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Internal);
  EXPECT_NE(result.error().message.find("device observation failed"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "runner exploded"));
}

TEST(DeviceEnumerator, WarnsWhenOutputWasTruncated) {
  platform::Runner runner = [](const std::vector<std::string>& argv,
                               const platform::ProcessOptions&) {
    platform::ProcessResult result = ok_result();
    if (argv.front() == "adb") {
      result.stdout_text = "List of devices attached\nSERIAL\tdevice\n";
      result.truncated = true;
    }
    return result;
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().warnings.size(), 1u);
  EXPECT_NE(result.value().warnings[0].find("truncated"), std::string::npos);
}

TEST(DeviceEnumerator, PropagatesParserWarnings) {
  platform::Runner runner = [](const std::vector<std::string>& argv,
                               const platform::ProcessOptions&) {
    if (argv.front() == "adb") {
      return ok_result("List of devices attached\nSERIAL\tweird-state\n");
    }
    return ok_result();
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().devices.size(), 1u);
  ASSERT_EQ(result.value().warnings.size(), 1u);
  EXPECT_NE(result.value().warnings[0].find("weird-state"), std::string::npos);
}

TEST(DeviceEnumerator, MapsFastbootToolNotFoundWithItsOwnHint) {
  platform::Runner runner = [](const std::vector<std::string>& argv,
                               const platform::ProcessOptions&) {
    if (argv.front() == "adb") {
      return ok_result("List of devices attached\n");
    }
    return process_error(platform::ProcessError::ToolNotFound, "not found");
  };

  services::DeviceEnumerator enumerator(runner);
  auto result = enumerator.enumerate(domain::ToolPaths{}, {});
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ToolNotFound);
  EXPECT_NE(result.error().hint.find("--fastboot-path"), std::string::npos);
}
