#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/error.h"
#include "domain/command.h"

using namespace ft::domain;
using ft::core::ErrorCode;

namespace {

class TempFile {
 public:
  explicit TempFile(std::string content) {
    static int counter = 0;
    path_ = std::filesystem::temp_directory_path() /
            ("ft_test_image_" + std::to_string(::getpid()) + "_" + std::to_string(counter++));
    std::ofstream out(path_, std::ios::binary);
    out << content;
  }

  ~TempFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }

  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;

  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

}  // namespace

TEST(AdbCommandBuilder, BuildsDevicesWithoutSerial) {
  const AdbCommandBuilder builder;
  const Command command = builder.devices_l();
  const std::vector<std::string> expected{"adb", "devices", "-l"};
  EXPECT_EQ(command.argv, expected);
  EXPECT_FALSE(command.has_risk());
}

TEST(AdbCommandBuilder, PlacesSerialBeforeSubcommand) {
  AdbCommandBuilder builder("/opt/platform-tools/adb");
  builder.serial("R58M123456A");
  const Command command = builder.devices_l();
  const std::vector<std::string> expected{"/opt/platform-tools/adb", "-s", "R58M123456A",
                                          "devices", "-l"};
  EXPECT_EQ(command.argv, expected);
}

TEST(AdbCommandBuilder, RebootingTargetAndShellArguments) {
  AdbCommandBuilder builder;
  builder.serial("SERIAL1");

  const Command reboot = builder.reboot("bootloader");
  const std::vector<std::string> expected_reboot{"adb", "-s", "SERIAL1", "reboot", "bootloader"};
  EXPECT_EQ(reboot.argv, expected_reboot);

  const Command shell = builder.shell({"getprop", "ro.product.model"});
  const std::vector<std::string> expected_shell{"adb", "-s", "SERIAL1", "shell", "getprop",
                                                "ro.product.model"};
  EXPECT_EQ(shell.argv, expected_shell);
}

TEST(AdbCommandBuilder, EmptySerialClearsSelection) {
  AdbCommandBuilder builder;
  builder.serial("SERIAL1");
  builder.serial("");
  const Command command = builder.devices_l();
  const std::vector<std::string> expected{"adb", "devices", "-l"};
  EXPECT_EQ(command.argv, expected);
}

TEST(FastbootCommandBuilder, PlacesSerialBeforeSubcommand) {
  FastbootCommandBuilder builder("/opt/platform-tools/fastboot");
  builder.serial("ZY223ABC");
  const Command command = builder.devices_l();
  const std::vector<std::string> expected{"/opt/platform-tools/fastboot", "-s", "ZY223ABC",
                                          "devices", "-l"};
  EXPECT_EQ(command.argv, expected);
}

TEST(FastbootCommandBuilder, RebootsWithOptionalMode) {
  FastbootCommandBuilder builder;
  builder.serial("S1");

  const Command plain = builder.reboot();
  const std::vector<std::string> expected_plain{"fastboot", "-s", "S1", "reboot"};
  EXPECT_EQ(plain.argv, expected_plain);

  const Command fastbootd = builder.reboot("fastboot");
  const std::vector<std::string> expected_fastbootd{"fastboot", "-s", "S1", "reboot", "fastboot"};
  EXPECT_EQ(fastbootd.argv, expected_fastbootd);
}

TEST(FastbootCommandBuilder, BuildsGetvarAndAllowsColonInVariable) {
  FastbootCommandBuilder builder;
  builder.serial("S1");

  auto result = builder.getvar("partition-size:boot_a");
  ASSERT_TRUE(result.ok()) << result.error().message;
  const std::vector<std::string> expected{"fastboot", "-s", "S1", "getvar",
                                          "partition-size:boot_a"};
  EXPECT_EQ(result.value().argv, expected);
  EXPECT_FALSE(result.value().has_risk());
}

TEST(FastbootCommandBuilder, BuildsFetchWithoutRiskNote) {
  FastbootCommandBuilder builder;
  builder.serial("S1");

  auto result = builder.fetch("boot_a", "/tmp/boot_a.img");
  ASSERT_TRUE(result.ok()) << result.error().message;
  const std::vector<std::string> expected{"fastboot", "-s", "S1", "fetch", "boot_a",
                                          "/tmp/boot_a.img"};
  EXPECT_EQ(result.value().argv, expected);
  EXPECT_FALSE(result.value().has_risk());

  auto empty_output = builder.fetch("boot_a", std::filesystem::path{});
  ASSERT_FALSE(empty_output.ok());
  EXPECT_EQ(empty_output.error().code, ErrorCode::Usage);
}

TEST(FastbootCommandBuilder, RejectsEmptyOrWhitespaceGetvarVariable) {
  FastbootCommandBuilder builder;

  auto empty = builder.getvar("");
  ASSERT_FALSE(empty.ok());
  EXPECT_EQ(empty.error().code, ErrorCode::Usage);

  auto spaced = builder.getvar("current slot");
  ASSERT_FALSE(spaced.ok());
  EXPECT_EQ(spaced.error().code, ErrorCode::Usage);
  EXPECT_NE(spaced.error().message.find("whitespace"), std::string::npos);
}

TEST(FastbootCommandBuilder, RejectsLeadingDashInGetvarAndPartitionNames) {
  TempFile image("payload");
  FastbootCommandBuilder builder;

  auto getvar = builder.getvar("--help");
  ASSERT_FALSE(getvar.ok());
  EXPECT_EQ(getvar.error().code, ErrorCode::Usage);
  EXPECT_NE(getvar.error().message.find("must not start with '-'"), std::string::npos);

  auto flash = builder.flash("--foo", image.path());
  ASSERT_FALSE(flash.ok());
  EXPECT_EQ(flash.error().code, ErrorCode::Usage);

  auto erase = builder.erase("--foo");
  ASSERT_FALSE(erase.ok());
  EXPECT_EQ(erase.error().code, ErrorCode::Usage);
}

TEST(FastbootCommandBuilder, FlashValidatesImageAndCarriesRiskNote) {
  TempFile image("fake-image-payload");
  FastbootCommandBuilder builder("/opt/platform-tools/fastboot");
  builder.serial("S1");

  auto result = builder.flash("boot_a", image.path());
  ASSERT_TRUE(result.ok()) << result.error().message;
  const Command& command = result.value();
  const std::vector<std::string> expected{"/opt/platform-tools/fastboot", "-s", "S1", "flash",
                                          "boot_a", image.path().string()};
  EXPECT_EQ(command.argv, expected);
  EXPECT_TRUE(command.has_risk());
  EXPECT_NE(command.risk_note.find("boot_a"), std::string::npos);
  EXPECT_NE(command.risk_note.find(image.path().string()), std::string::npos);
  EXPECT_NE(command.risk_note.find("brick"), std::string::npos);
}

TEST(FastbootCommandBuilder, FlashRejectsMissingImage) {
  const std::filesystem::path missing =
      std::filesystem::temp_directory_path() /
      ("ft_missing_image_" + std::to_string(::getpid()) + ".img");
  std::error_code ec;
  std::filesystem::remove(missing, ec);

  FastbootCommandBuilder builder;
  auto result = builder.flash("boot_a", missing);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::IoError);
  EXPECT_NE(result.error().message.find(missing.string()), std::string::npos);
}

TEST(FastbootCommandBuilder, FlashRejectsDirectory) {
  FastbootCommandBuilder builder;
  auto result = builder.flash("boot_a", std::filesystem::temp_directory_path());
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::IoError);
}

TEST(FastbootCommandBuilder, RejectsEmptyPartitionForFlashAndErase) {
  TempFile image("payload");
  FastbootCommandBuilder builder;

  auto flash = builder.flash("", image.path());
  ASSERT_FALSE(flash.ok());
  EXPECT_EQ(flash.error().code, ErrorCode::Usage);

  auto erase = builder.erase("");
  ASSERT_FALSE(erase.ok());
  EXPECT_EQ(erase.error().code, ErrorCode::Usage);
}

TEST(FastbootCommandBuilder, EraseCarriesRiskNote) {
  FastbootCommandBuilder builder;
  builder.serial("S1");

  auto result = builder.erase("userdata");
  ASSERT_TRUE(result.ok()) << result.error().message;
  const std::vector<std::string> expected{"fastboot", "-s", "S1", "erase", "userdata"};
  EXPECT_EQ(result.value().argv, expected);
  EXPECT_TRUE(result.value().has_risk());
  EXPECT_NE(result.value().risk_note.find("userdata"), std::string::npos);
}
