#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
#include "services/flash_service.h"
#include "test_util.h"

using namespace ft;
using namespace std::chrono_literals;

namespace {

platform::ProcessResult ok_result(std::string output = {}) {
  platform::ProcessResult result;
  result.error = platform::ProcessError::None;
  result.exit_code = 0;
  result.stdout_text = std::move(output);
  return result;
}


std::string_view subcommand(const std::vector<std::string>& argv) {
  std::size_t i = 1;
  while (i < argv.size()) {
    if (argv[i] == "-s" && i + 1 < argv.size()) {
      i += 2;
      continue;
    }
    if (!argv[i].empty() && argv[i].front() == '-') {
      ++i;
      continue;
    }
    return argv[i];
  }
  return {};
}

class OperationRunner {
 public:
  OperationRunner() = default;

  void set_adb_devices(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    adb_devices_ = std::move(results);
  }
  void set_fastboot_devices(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    fastboot_devices_ = std::move(results);
  }
  void set_flash_results(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    flash_ = std::move(results);
  }
  void set_erase_results(std::vector<platform::ProcessResult> results) {
    std::lock_guard<std::mutex> lock(mutex_);
    erase_ = std::move(results);
  }

  platform::Runner fn() {
    return [this](const std::vector<std::string>& argv,
                  const platform::ProcessOptions&) {
      std::lock_guard<std::mutex> lock(mutex_);
      calls_.push_back(argv);
      if (argv.empty()) {
        return ok_result();
      }
      const std::string_view command = subcommand(argv);
      if (argv.front() == "adb" && command == "devices") {
        return next(adb_devices_, adb_devices_calls_);
      }
      if (argv.front() == "fastboot" && command == "devices") {
        return next(fastboot_devices_, fastboot_devices_calls_);
      }
      if (argv.front() == "fastboot" && command == "flash") {
        return next(flash_, flash_calls_);
      }
      if (argv.front() == "fastboot" && command == "erase") {
        return next(erase_, erase_calls_);
      }
      return ok_result();
    };
  }

  std::vector<std::vector<std::string>> calls() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }

  std::size_t calls_with(std::string_view token) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const auto& call : calls_) {
      if (std::find(call.begin(), call.end(), token) != call.end()) {
        ++count;
      }
    }
    return count;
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
  std::vector<std::vector<std::string>> calls_;
  std::vector<platform::ProcessResult> adb_devices_;
  std::vector<platform::ProcessResult> fastboot_devices_;
  std::vector<platform::ProcessResult> flash_;
  std::vector<platform::ProcessResult> erase_;
  std::size_t adb_devices_calls_ = 0;
  std::size_t fastboot_devices_calls_ = 0;
  std::size_t flash_calls_ = 0;
  std::size_t erase_calls_ = 0;
};

class TempImage {
 public:
  explicit TempImage(std::string content = "dummy image\n") {
    static std::atomic<int> counter{0};
    path_ = std::filesystem::temp_directory_path() /
            ("ft_flash_test_" + std::to_string(::getpid()) + "_" +
             std::to_string(counter.fetch_add(1)) + ".img");
    rewrite(std::move(content));
  }
  ~TempImage() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }
  TempImage(const TempImage&) = delete;
  TempImage& operator=(const TempImage&) = delete;

  void rewrite(std::string content) const {
    std::ofstream out(path_, std::ios::binary);
    out << content;
  }

  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

services::OperationProcessOptions processes() {
  services::OperationProcessOptions options;
  options.observe.timeout = 10s;
  options.execute.timeout = 0ms;
  return options;
}

std::string flash_token(const std::string& serial, const std::string& partition,
                        const std::filesystem::path& image) {
  auto fingerprint = core::fingerprint_file(image);
  if (!fingerprint.ok()) {
    return {};
  }
  return services::flash_confirmation_token(serial, partition, fingerprint.value());
}

}  // namespace

TEST(FlashService, UnconfirmedAndTokenlessRequestsStartNoProcesses) {
  OperationRunner runner;
  services::FlashService service(runner.fn());
  const TempImage image;

  services::FlashRequest request;
  request.serial = "SERIAL";
  request.partition = "logo";
  request.image = image.path();
  request.confirmed = false;

  auto result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.calls().empty());

  request.confirmed = true;
  request.confirmation_token.clear();
  result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(FlashService, FlashHappyPathUsesSelectedSerial) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\n")});
  runner.set_fastboot_devices({ok_result("SERIAL\tfastboot\n")});
  runner.set_flash_results({ok_result("Finished. Total time: 0.001s\n")});
  services::FlashService service(runner.fn());
  const TempImage image;

  services::FlashRequest request;
  request.partition = "logo";
  request.image = image.path();
  request.confirmed = true;
  request.confirmation_token = flash_token("SERIAL", "logo", image.path());

  auto result = service.flash(request, {}, processes());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(runner.calls_with("flash"), 1u);
  for (const auto& call : runner.calls()) {
    if (std::find(call.begin(), call.end(), "flash") == call.end()) {
      continue;
    }
    ASSERT_GE(call.size(), 6u);
    EXPECT_EQ(call[0], "fastboot");
    EXPECT_EQ(call[1], "-s");
    EXPECT_EQ(call[2], "SERIAL");
    EXPECT_EQ(call[3], "flash");
    EXPECT_EQ(call[4], "logo");
    EXPECT_EQ(call[5], image.path().string());
  }
}

TEST(FlashService, FlashWrongStateAndMultipleDevicesDoNotFlash) {
  {
    OperationRunner runner;
    runner.set_adb_devices({ok_result("List of devices attached\nSERIAL\tdevice\n")});
    runner.set_fastboot_devices({ok_result("")});
    services::FlashService service(runner.fn());
    const TempImage image;

    services::FlashRequest request;
    request.partition = "logo";
    request.image = image.path();
    request.confirmed = true;
    request.confirmation_token = flash_token("SERIAL", "logo", image.path());

    auto result = service.flash(request, {}, processes());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
    EXPECT_EQ(runner.calls_with("flash"), 0u);
  }
  {
    OperationRunner runner;
    runner.set_adb_devices(
        {ok_result("List of devices attached\nA\tdevice\nB\tdevice\n")});
    runner.set_fastboot_devices({ok_result("")});
    services::FlashService service(runner.fn());
    const TempImage image;

    services::FlashRequest request;
    request.partition = "logo";
    request.image = image.path();
    request.confirmed = true;
    request.confirmation_token = flash_token("SERIAL", "logo", image.path());

    auto result = service.flash(request, {}, processes());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::MultipleDevices);
    EXPECT_EQ(runner.calls_with("flash"), 0u);
  }
}

TEST(FlashService, FlashInvalidTokenAndChangedImageDoNotFlash) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\n")});
  runner.set_fastboot_devices({ok_result("SERIAL\tfastboot\n")});
  services::FlashService service(runner.fn());
  TempImage image;

  services::FlashRequest request;
  request.partition = "logo";
  request.image = image.path();
  request.confirmed = true;
  request.confirmation_token = "wrong-token";
  auto result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_EQ(runner.calls_with("flash"), 0u);

  request.confirmation_token = flash_token("SERIAL", "logo", image.path());
  image.rewrite("different image content\n");
  result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_EQ(runner.calls_with("flash"), 0u);
}

TEST(FlashService, FlashMissingImageFailsBeforeDeviceSelection) {
  OperationRunner runner;
  services::FlashService service(runner.fn());
  services::FlashRequest request;
  request.partition = "logo";
  request.image = "/tmp/ft_missing_image_for_flash_test.img";
  request.confirmed = true;
  request.confirmation_token = "nonempty";

  auto result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::IoError);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(FlashService, FlashProcessFailureIsStructured) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\n")});
  runner.set_fastboot_devices({ok_result("SERIAL\tfastboot\n")});
  auto failed = ok_result("fastboot: error: write failed\n");
  failed.exit_code = 1;
  failed.stderr_text = "fastboot: error: write failed\n";
  runner.set_flash_results({failed});
  services::FlashService service(runner.fn());
  const TempImage image;

  services::FlashRequest request;
  request.partition = "logo";
  request.image = image.path();
  request.confirmed = true;
  request.confirmation_token = flash_token("SERIAL", "logo", image.path());

  auto result = service.flash(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  ASSERT_TRUE(result.error().exit_status.has_value());
  EXPECT_EQ(*result.error().exit_status, 1);
  EXPECT_TRUE(error_context_contains(result.error(), "write failed"));
}

TEST(FlashService, PrepareFlashDoesNotExecuteAndCarriesRiskAndFingerprint) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\n")});
  runner.set_fastboot_devices({ok_result("SERIAL\tfastboot\n")});
  services::FlashService service(runner.fn());
  const TempImage image;

  services::FlashRequest request;
  request.partition = "logo";
  request.image = image.path();
  auto prepared = service.prepare_flash(request, {}, processes().observe);
  ASSERT_TRUE(prepared.ok()) << prepared.error().message;
  EXPECT_EQ(prepared.value().device.serial, "SERIAL");
  EXPECT_FALSE(prepared.value().command.risk_note.empty());
  EXPECT_NE(prepared.value().command.risk_note.find("brick"), std::string::npos);
  ASSERT_TRUE(prepared.value().image_fingerprint.has_value());
  EXPECT_EQ(prepared.value().image_fingerprint->sha256,
            core::sha256_hex("dummy image\n"));
  EXPECT_EQ(runner.calls_with("flash"), 0u);
}

TEST(FlashService, EraseRequiresConfirmationAndRunsErase) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\n")});
  runner.set_fastboot_devices({ok_result("SERIAL\tfastboot\n")});
  runner.set_erase_results({ok_result("Finished. Total time: 0.001s\n")});
  services::FlashService service(runner.fn());

  services::EraseRequest request;
  request.partition = "logo";
  request.confirmed = false;
  auto refused = service.erase(request, {}, processes());
  ASSERT_FALSE(refused.ok());
  EXPECT_EQ(refused.error().code, core::ErrorCode::SafetyRefused);
  EXPECT_TRUE(runner.calls().empty());

  request.confirmed = true;
  request.confirmation_token = services::erase_confirmation_token("SERIAL", "logo");
  auto result = service.erase(request, {}, processes());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(runner.calls_with("erase"), 1u);
}

TEST(FlashService, EraseWrongStateDoesNotErase) {
  OperationRunner runner;
  runner.set_adb_devices({ok_result("List of devices attached\nSERIAL\tdevice\n")});
  runner.set_fastboot_devices({ok_result("")});
  services::FlashService service(runner.fn());

  services::EraseRequest request;
  request.partition = "logo";
  request.confirmed = true;
  request.confirmation_token = services::erase_confirmation_token("SERIAL", "logo");

  auto result = service.erase(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
  EXPECT_EQ(runner.calls_with("erase"), 0u);
}

TEST(FlashService, ConfirmationTokensBindOperationSerialPartitionAndImage) {
  const core::FileFingerprint first{10, "aaaa"};
  const core::FileFingerprint second{10, "bbbb"};
  EXPECT_EQ(services::flash_confirmation_token("A", "logo", first),
            services::flash_confirmation_token("A", "logo", first));
  EXPECT_NE(services::flash_confirmation_token("A", "logo", first),
            services::flash_confirmation_token("B", "logo", first));
  EXPECT_NE(services::flash_confirmation_token("A", "logo", first),
            services::flash_confirmation_token("A", "boot", first));
  EXPECT_NE(services::flash_confirmation_token("A", "logo", first),
            services::flash_confirmation_token("A", "logo", second));
  EXPECT_NE(services::erase_confirmation_token("A", "logo"),
            services::erase_confirmation_token("A", "boot"));
  EXPECT_NE(services::flash_confirmation_token("A", "logo", first),
            services::erase_confirmation_token("A", "logo"));
}
