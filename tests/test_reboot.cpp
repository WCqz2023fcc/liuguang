#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "core/error.h"
#include "domain/reboot.h"

using namespace ft;

namespace {

std::vector<std::string> reboot_target_tokens() {
  return {"system", "recovery", "bootloader", "fastbootd", "edl"};
}

}  // namespace

TEST(RebootTarget, TokensRoundTrip) {
  for (const std::string& token : reboot_target_tokens()) {
    const auto target = domain::reboot_target_from_token(token);
    ASSERT_TRUE(target.has_value()) << token;
    EXPECT_EQ(domain::to_string(*target), token);
  }
  EXPECT_FALSE(domain::reboot_target_from_token("fastboot").has_value());
  EXPECT_FALSE(domain::reboot_target_from_token("reboot").has_value());
  EXPECT_FALSE(domain::reboot_target_from_token("").has_value());
}

TEST(RebootTarget, RiskNotesAreTargetSpecific) {
  const std::string system = domain::reboot_risk_note(domain::RebootTarget::System);
  const std::string recovery = domain::reboot_risk_note(domain::RebootTarget::Recovery);
  const std::string bootloader = domain::reboot_risk_note(domain::RebootTarget::Bootloader);
  const std::string fastbootd = domain::reboot_risk_note(domain::RebootTarget::Fastbootd);
  const std::string edl = domain::reboot_risk_note(domain::RebootTarget::Edl);
  for (const std::string& note : {system, recovery, bootloader, fastbootd, edl}) {
    EXPECT_FALSE(note.empty());
  }
  EXPECT_NE(system, recovery);
  EXPECT_NE(system, bootloader);
  EXPECT_NE(recovery, bootloader);
  EXPECT_NE(bootloader, fastbootd);
  EXPECT_NE(edl, fastbootd);
}

TEST(BuildRebootCommand, MapsTargetsToArgvAndRisk) {
  domain::ToolPaths tools;
  tools.adb = "/opt/adb";
  tools.fastboot = "/opt/fastboot";

  const auto system = domain::build_reboot_command(
      domain::RebootTarget::System, domain::RebootMode::Adb, tools, "S1");
  ASSERT_TRUE(system.ok()) << system.error().message;
  EXPECT_EQ(system.value().argv,
            (std::vector<std::string>{"/opt/adb", "-s", "S1", "reboot"}));
  EXPECT_FALSE(system.value().risk_note.empty());

  const auto recovery =
      domain::build_reboot_command(domain::RebootTarget::Recovery,
                                   domain::RebootMode::Adb, tools, "S1");
  ASSERT_TRUE(recovery.ok()) << recovery.error().message;
  EXPECT_EQ(recovery.value().argv,
            (std::vector<std::string>{"/opt/adb", "-s", "S1", "reboot", "recovery"}));

  const auto bootloader =
      domain::build_reboot_command(domain::RebootTarget::Bootloader,
                                   domain::RebootMode::Adb, tools, "S1");
  ASSERT_TRUE(bootloader.ok()) << bootloader.error().message;
  EXPECT_EQ(bootloader.value().argv,
            (std::vector<std::string>{"/opt/adb", "-s", "S1", "reboot", "bootloader"}));

  const auto fastbootd = domain::build_reboot_command(
      domain::RebootTarget::Fastbootd, domain::RebootMode::Fastboot, tools, "S1");
  ASSERT_TRUE(fastbootd.ok()) << fastbootd.error().message;
  EXPECT_EQ(fastbootd.value().argv, (std::vector<std::string>{"/opt/fastboot", "-s", "S1",
                                                              "reboot", "fastboot"}));
  EXPECT_NE(fastbootd.value().risk_note, system.value().risk_note);

  const auto fastboot_system = domain::build_reboot_command(
      domain::RebootTarget::System, domain::RebootMode::Fastboot, tools, "S1");
  ASSERT_TRUE(fastboot_system.ok()) << fastboot_system.error().message;
  EXPECT_EQ(fastboot_system.value().argv,
            (std::vector<std::string>{"/opt/fastboot", "-s", "S1", "reboot"}));

  const auto adb_fastbootd = domain::build_reboot_command(
      domain::RebootTarget::Fastbootd, domain::RebootMode::Adb, tools, "S1");
  ASSERT_TRUE(adb_fastbootd.ok()) << adb_fastbootd.error().message;
  EXPECT_EQ(adb_fastbootd.value().argv,
            (std::vector<std::string>{"/opt/adb", "-s", "S1", "reboot", "fastboot"}));
}

TEST(BuildRebootCommand, OmitsSerialWhenEmpty) {
  const auto command = domain::build_reboot_command(
      domain::RebootTarget::System, domain::RebootMode::Adb, {}, "");
  ASSERT_TRUE(command.ok()) << command.error().message;
  EXPECT_EQ(command.value().argv, (std::vector<std::string>{"adb", "reboot"}));
}

TEST(BuildRebootCommand, EdlIsRejected) {
  const auto command = domain::build_reboot_command(
      domain::RebootTarget::Edl, domain::RebootMode::Fastboot, {}, "S1");
  ASSERT_FALSE(command.ok());
  EXPECT_EQ(command.error().code, core::ErrorCode::Usage);
  EXPECT_NE(command.error().message.find("EDL"), std::string::npos);
  EXPECT_NE(command.error().message.find("no command was run"), std::string::npos);
  EXPECT_FALSE(command.error().hint.empty());
}
