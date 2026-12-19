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
#include "services/backup_service.h"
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

class BackupRunner {
 public:
  BackupRunner(std::string fetch_content, std::uintmax_t reported_size,
               std::string adb_devices = "List of devices attached\n",
               std::string fastboot_devices = "SERIAL\tfastboot\n",
               bool fail_fetch = false, bool report_size = true)
      : fetch_content_(std::move(fetch_content)),
        reported_size_(reported_size),
        adb_devices_(std::move(adb_devices)),
        fastboot_devices_(std::move(fastboot_devices)),
        fail_fetch_(fail_fetch),
        report_size_(report_size) {}

  void set_fetch_stderr(std::string value) {
    std::lock_guard<std::mutex> lock(mutex_);
    fetch_stderr_ = std::move(value);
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
        return ok_result(adb_devices_);
      }
      if (argv.front() == "fastboot" && command == "devices") {
        return ok_result(fastboot_devices_);
      }
      if (argv.front() == "fastboot" && command == "fetch") {
        if (!argv.empty()) {
          std::ofstream out(argv.back(), std::ios::binary);
          out << fetch_content_;
        }
        if (fail_fetch_) {
          auto failed = ok_result();
          failed.exit_code = 1;
          failed.stderr_text = fetch_stderr_;
          return failed;
        }
        return ok_result("Finished. Total time: 0.001s\n");
      }
      if (argv.front() == "fastboot" && command == "getvar") {
        if (!report_size_) {
          return ok_result("Finished. Total time: 0.001s\n");
        }
        return ok_result("(bootloader) partition-size:logo: " +
                         std::to_string(reported_size_) +
                         "\nFinished. Total time: 0.001s\n");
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
  mutable std::mutex mutex_;
  std::string fetch_content_;
  std::uintmax_t reported_size_;
  std::string adb_devices_;
  std::string fastboot_devices_;
  bool fail_fetch_;
  bool report_size_;
  std::string fetch_stderr_ = "fastboot: error: fetch failed\n";
  std::vector<std::vector<std::string>> calls_;
};

class TempDir {
 public:
  TempDir() {
    static std::atomic<int> counter{0};
    path_ = std::filesystem::temp_directory_path() /
            ("ft_backup_test_" + std::to_string(::getpid()) + "_" +
             std::to_string(counter.fetch_add(1)));
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
    std::filesystem::create_directories(path_);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

services::OperationProcessOptions processes() {
  services::OperationProcessOptions options;
  options.observe.timeout = 10s;
  options.execute.timeout = 0ms;
  return options;
}

std::string read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace

TEST(BackupService, BackupCreatesImageAndManifestAndVerifies) {
  const std::string content = "dummy image\n";
  BackupRunner runner(content, content.size());
  services::BackupService service(runner.fn());
  TempDir dir;
  const auto image = dir.path() / "logo.img";

  services::BackupRequest request;
  request.partition = "logo";
  request.image = image;
  auto backed_up = service.backup(request, {}, processes());
  ASSERT_TRUE(backed_up.ok()) << backed_up.error().message;
  EXPECT_EQ(backed_up.value().serial, "SERIAL");
  EXPECT_EQ(backed_up.value().partition, "logo");
  EXPECT_EQ(backed_up.value().image, image);
  EXPECT_EQ(backed_up.value().fingerprint.size, content.size());
  EXPECT_EQ(backed_up.value().fingerprint.sha256, core::sha256_hex(content));
  EXPECT_TRUE(std::filesystem::is_regular_file(image));
  EXPECT_EQ(read_file(image), content);

  const auto manifest_path = services::backup_manifest_path(image);
  EXPECT_TRUE(std::filesystem::is_regular_file(manifest_path));
  const std::string manifest = read_file(manifest_path);
  EXPECT_NE(manifest.find("format=ft-backup-v1"), std::string::npos);
  EXPECT_NE(manifest.find("partition=logo"), std::string::npos);
  EXPECT_NE(manifest.find("serial=SERIAL"), std::string::npos);
  EXPECT_NE(manifest.find("size=12"), std::string::npos);
  EXPECT_NE(manifest.find("sha256=" + core::sha256_hex(content)), std::string::npos);
  EXPECT_GE(runner.calls_with("fetch"), 1u);

  auto verified = service.verify(image);
  ASSERT_TRUE(verified.ok()) << verified.error().message;
  EXPECT_EQ(verified.value().partition, "logo");
  EXPECT_EQ(verified.value().serial, "SERIAL");
  EXPECT_EQ(verified.value().fingerprint.sha256, core::sha256_hex(content));
}

TEST(BackupService, BackupRefusesExistingOutputs) {
  BackupRunner runner("dummy image\n", 12);
  services::BackupService service(runner.fn());
  TempDir dir;
  const auto image = dir.path() / "logo.img";
  {
    std::ofstream out(image);
    out << "existing";
  }

  services::BackupRequest request;
  request.partition = "logo";
  request.image = image;
  auto result = service.backup(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::IoError);
  EXPECT_NE(result.error().message.find("already exists"), std::string::npos);
  EXPECT_TRUE(runner.calls().empty());
}

TEST(BackupService, BackupRejectsSizeMismatchAndCleansPartialFiles) {
  BackupRunner runner("dummy image\n", 99);
  services::BackupService service(runner.fn());
  TempDir dir;
  const auto image = dir.path() / "logo.img";

  services::BackupRequest request;
  request.partition = "logo";
  request.image = image;
  auto result = service.backup(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::IoError);
  EXPECT_NE(result.error().message.find("does not match"), std::string::npos);
  EXPECT_FALSE(std::filesystem::exists(image));
  EXPECT_FALSE(std::filesystem::exists(services::backup_manifest_path(image)));
  std::filesystem::path partial = image;
  partial += ".ftpartial";
  EXPECT_FALSE(std::filesystem::exists(partial));
}

TEST(BackupService, UnsupportedFetchReportsActionableError) {
  BackupRunner runner("dummy image\n", 12, "List of devices attached\n",
                      "SERIAL\tfastboot\n", true);
  runner.set_fetch_stderr(
      "fastboot: error: Unable to get max-fetch-size. Device does not support fetch command.\n");
  services::BackupService service(runner.fn());
  TempDir dir;

  services::BackupRequest request;
  request.partition = "logo";
  request.image = dir.path() / "logo.img";
  auto result = service.backup(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_NE(result.error().message.find("does not support fastboot fetch"), std::string::npos);
  EXPECT_NE(result.error().hint.find("unavailable"), std::string::npos);
  EXPECT_FALSE(std::filesystem::exists(request.image));
}

TEST(BackupService, BackupFetchFailureIsStructuredAndLeavesNoOutput) {
  BackupRunner runner("dummy image\n", 12, "List of devices attached\n",
                      "SERIAL\tfastboot\n", true);
  services::BackupService service(runner.fn());
  TempDir dir;
  const auto image = dir.path() / "logo.img";

  services::BackupRequest request;
  request.partition = "logo";
  request.image = image;
  auto result = service.backup(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::NonZeroExit);
  EXPECT_FALSE(std::filesystem::exists(image));
  EXPECT_FALSE(std::filesystem::exists(services::backup_manifest_path(image)));
}

TEST(BackupService, BackupRequiresFastbootAndReportsMissingSize) {
  {
    BackupRunner runner("dummy image\n", 12, "List of devices attached\nSERIAL\tdevice\n",
                        "");
    services::BackupService service(runner.fn());
    TempDir dir;
    services::BackupRequest request;
    request.partition = "logo";
    request.image = dir.path() / "logo.img";
    auto result = service.backup(request, {}, processes());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::WrongDeviceState);
    EXPECT_EQ(runner.calls_with("fetch"), 0u);
  }
  {
    BackupRunner runner("dummy image\n", 12, "List of devices attached\n",
                        "SERIAL\tfastboot\n", false, false);
    services::BackupService service(runner.fn());
    TempDir dir;
    services::BackupRequest request;
    request.partition = "logo";
    request.image = dir.path() / "logo.img";
    auto result = service.backup(request, {}, processes());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
    EXPECT_FALSE(std::filesystem::exists(request.image));
  }
}

TEST(BackupService, VerifyDetectsCorruptionAndMissingManifest) {
  const std::string content = "dummy image\n";
  BackupRunner runner(content, content.size());
  services::BackupService service(runner.fn());
  TempDir dir;
  const auto image = dir.path() / "logo.img";
  services::BackupRequest request;
  request.partition = "logo";
  request.image = image;
  ASSERT_TRUE(service.backup(request, {}, processes()).ok());

  {
    std::ofstream out(image, std::ios::binary);
    out << "corrupted image\n";
  }
  auto corrupted = service.verify(image);
  ASSERT_FALSE(corrupted.ok());
  EXPECT_EQ(corrupted.error().code, core::ErrorCode::IoError);
  EXPECT_NE(corrupted.error().message.find("verification failed"), std::string::npos);

  std::filesystem::remove(services::backup_manifest_path(image));
  auto missing = service.verify(image);
  ASSERT_FALSE(missing.ok());
  EXPECT_EQ(missing.error().code, core::ErrorCode::IoError);
}

TEST(BackupService, VerifyRejectsMalformedManifest) {
  services::BackupService service;
  TempDir dir;
  const auto image = dir.path() / "fake.img";
  {
    std::ofstream out(image, std::ios::binary);
    out << "some bytes";
  }
  {
    std::ofstream out(services::backup_manifest_path(image), std::ios::binary);
    out << "format=ft-backup-v1\npartition=logo\n";
  }
  auto result = service.verify(image);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("missing required field"), std::string::npos);
}

TEST(BackupService, RejectsInvalidSerialBeforeTools) {
  BackupRunner runner("dummy image\n", 12);
  services::BackupService service(runner.fn());
  TempDir dir;
  services::BackupRequest request;
  request.serial = "bad serial";
  request.partition = "logo";
  request.image = dir.path() / "logo.img";
  auto result = service.backup(request, {}, processes());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::Usage);
  EXPECT_TRUE(runner.calls().empty());
}
