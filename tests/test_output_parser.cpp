#include <gtest/gtest.h>

#include <string>

#include "domain/output_parser.h"
#include "platform/process.h"
#include "test_util.h"

using namespace ft::domain;
using ft::core::ErrorCode;

namespace {

std::string getvar_value(const GetvarParseResult& result, const std::string& key) {
  for (const auto& entry : result.entries) {
    if (entry.key == key) {
      return entry.value;
    }
  }
  return "<missing>";
}

}  // namespace

TEST(DeviceStateTokens, MapsKnownStatesAndCanonicalNames) {
  EXPECT_EQ(device_state_from_token("device"), DeviceState::AdbDevice);
  EXPECT_EQ(device_state_from_token("offline"), DeviceState::Offline);
  EXPECT_EQ(device_state_from_token("unauthorized"), DeviceState::Unauthorized);
  EXPECT_EQ(device_state_from_token("authorizing"), DeviceState::Authorizing);
  EXPECT_EQ(device_state_from_token("recovery"), DeviceState::Recovery);
  EXPECT_EQ(device_state_from_token("sideload"), DeviceState::Sideload);
  EXPECT_EQ(device_state_from_token("bootloader"), DeviceState::Fastboot);
  EXPECT_EQ(device_state_from_token("fastboot"), DeviceState::Fastboot);
  EXPECT_EQ(device_state_from_token("fastbootd"), DeviceState::Fastbootd);
  EXPECT_EQ(device_state_from_token("host"), DeviceState::Host);
  EXPECT_EQ(device_state_from_token("mystery"), DeviceState::Unknown);

  EXPECT_EQ(std::string(to_string(DeviceState::AdbDevice)), "device");
  EXPECT_EQ(std::string(to_string(DeviceState::Unknown)), "unknown");
  EXPECT_EQ(std::string(to_string(DeviceTransport::Adb)), "adb");
  EXPECT_EQ(std::string(to_string(DeviceTransport::Fastboot)), "fastboot");
}

TEST(ParseAdbDevices, ParsesFixtureAndSkipsDaemonMessages) {
  auto result = parse_adb_devices(read_fixture("adb_devices_l.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 5u);
  EXPECT_TRUE(parsed.warnings.empty());

  const Device& first = parsed.devices[0];
  EXPECT_EQ(first.serial, "R58M123456A");
  EXPECT_EQ(first.state, DeviceState::AdbDevice);
  EXPECT_EQ(first.raw_state, "device");
  EXPECT_EQ(first.transport, DeviceTransport::Adb);
  ASSERT_EQ(first.properties.size(), 4u);
  EXPECT_EQ(first.properties.at("product"), "dreamlte");
  EXPECT_EQ(first.properties.at("model"), "SM_G950F");
  EXPECT_EQ(first.properties.at("device"), "dreamlte");
  EXPECT_EQ(first.properties.at("transport_id"), "1");

  EXPECT_EQ(parsed.devices[1].serial, "emulator-5554");
  EXPECT_EQ(parsed.devices[1].state, DeviceState::Offline);
  EXPECT_EQ(parsed.devices[2].serial, "ZY223ABC");
  EXPECT_EQ(parsed.devices[2].state, DeviceState::Unauthorized);
  EXPECT_EQ(parsed.devices[3].serial, "0123456789ABCDEF");
  EXPECT_EQ(parsed.devices[3].state, DeviceState::Recovery);

  const Device& tcp = parsed.devices[4];
  EXPECT_EQ(tcp.serial, "192.168.1.5:5555");
  EXPECT_EQ(tcp.state, DeviceState::AdbDevice);
  ASSERT_EQ(tcp.properties.size(), 4u);
  EXPECT_EQ(tcp.properties.at("transport_id"), "7");
}

TEST(ParseAdbDevices, WarnsOnUnknownStateButKeepsDevice) {
  auto result = parse_adb_devices(read_fixture("adb_devices_unknown.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 1u);
  EXPECT_EQ(parsed.devices[0].serial, "BADSERIAL");
  EXPECT_EQ(parsed.devices[0].state, DeviceState::Unknown);
  EXPECT_EQ(parsed.devices[0].raw_state, "connecting");
  ASSERT_EQ(parsed.warnings.size(), 1u);
  EXPECT_NE(parsed.warnings[0].find("connecting"), std::string::npos);
  EXPECT_NE(parsed.warnings[0].find("BADSERIAL"), std::string::npos);
}

TEST(ParseAdbDevices, ParsesNoPermissionsState) {
  auto result = parse_adb_devices(read_fixture("adb_devices_no_permissions.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 1u);
  EXPECT_EQ(parsed.devices[0].state, DeviceState::Unknown);
  EXPECT_EQ(parsed.devices[0].raw_state, "no permissions");
  EXPECT_TRUE(parsed.devices[0].properties.empty());
  ASSERT_EQ(parsed.warnings.size(), 1u);
  EXPECT_NE(parsed.warnings[0].find("no permissions"), std::string::npos);
}

TEST(ParseAdbDevices, HeaderOnlyIsEmptySuccess) {
  auto result = parse_adb_devices("List of devices attached\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().devices.empty());
  EXPECT_TRUE(result.value().warnings.empty());
}

TEST(ParseAdbDevices, RejectsEmptyOutput) {
  auto result = parse_adb_devices("");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("List of devices attached"), std::string::npos);
}

TEST(ParseAdbDevices, RequiresHeaderEvenWhenLineLooksLikeADevice) {
  auto result = parse_adb_devices("R58M123456A\tdevice\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_TRUE(error_context_contains(result.error(), "R58M123456A"));
}

TEST(ParseAdbDevices, RejectsMalformedLineWithOutputTail) {
  auto result = parse_adb_devices("List of devices attached\nONLYONE\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("line 2"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "ONLYONE"));
}

TEST(ParseAdbDevices, RejectsErrorTextWithoutHeader) {
  auto result = parse_adb_devices("adb: failed to start server\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_TRUE(error_context_contains(result.error(), "failed to start server"));
}

TEST(ParseFastbootDevices, ParsesFixture) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_l.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 3u);
  EXPECT_TRUE(parsed.warnings.empty());

  const Device& first = parsed.devices[0];
  EXPECT_EQ(first.serial, "R58M123456A");
  EXPECT_EQ(first.state, DeviceState::Fastboot);
  EXPECT_EQ(first.raw_state, "fastboot");
  EXPECT_EQ(first.transport, DeviceTransport::Fastboot);

  const Device& second = parsed.devices[1];
  EXPECT_EQ(second.serial, "ZY223ABC");
  ASSERT_EQ(second.properties.size(), 1u);
  EXPECT_EQ(second.properties.at("usb"), "1-1");

  EXPECT_EQ(parsed.devices[2].serial, "192.168.1.5:5555");
  EXPECT_EQ(parsed.devices[2].state, DeviceState::Fastboot);
}

TEST(ParseFastbootDevices, EmptyOutputIsEmptySuccess) {
  auto result = parse_fastboot_devices("");
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().devices.empty());
}

TEST(ParseFastbootDevices, AcceptsSerialOnlyLine) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_serial_only.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().devices.size(), 1u);
  EXPECT_EQ(result.value().devices[0].serial, "R58M123456A");
  EXPECT_EQ(result.value().devices[0].state, DeviceState::Fastboot);
  EXPECT_TRUE(result.value().devices[0].raw_state.empty());
}

TEST(ParseFastbootDevices, AcceptsIndentedPropertyContinuationLines) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_l_properties.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 2u);
  EXPECT_EQ(parsed.devices[0].serial, "ff4a1341");
  EXPECT_EQ(parsed.devices[0].state, DeviceState::Fastboot);
  EXPECT_EQ(parsed.devices[0].properties.at("usb"), "2-3");
  EXPECT_EQ(parsed.devices[1].serial, "R58M123456A");
  EXPECT_EQ(parsed.devices[1].properties.at("usb"), "1-1");
  EXPECT_TRUE(parsed.warnings.empty());
}

TEST(ParseFastbootDevices, RejectsOrphanPropertyAndIndentedStateLines) {
  auto orphan = parse_fastboot_devices(" usb:2-3\n");
  ASSERT_FALSE(orphan.ok());
  EXPECT_EQ(orphan.error().code, ErrorCode::ParseError);
  EXPECT_NE(orphan.error().message.find("empty serial"), std::string::npos);
  EXPECT_NE(orphan.error().message.find("line 1"), std::string::npos);

  auto indented_state = parse_fastboot_devices("R58M123456A\tfastboot\n fastboot\n");
  ASSERT_FALSE(indented_state.ok());
  EXPECT_EQ(indented_state.error().code, ErrorCode::ParseError);
  EXPECT_NE(indented_state.error().message.find("empty serial"), std::string::npos);
  EXPECT_NE(indented_state.error().message.find("line 2"), std::string::npos);
}

TEST(ParseFastbootDevices, RejectsEmptySerialLine) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_bad.txt"));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("empty serial"), std::string::npos);
  EXPECT_NE(result.error().message.find("line 1"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "fastboot"));
}

TEST(ParseFastbootDevices, SkipsNoPermissionsLineWithWarning) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_no_permissions.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 1u);
  EXPECT_EQ(parsed.devices[0].serial, "R58M123456A");
  EXPECT_EQ(parsed.devices[0].state, DeviceState::Fastboot);
  ASSERT_EQ(parsed.warnings.size(), 1u);
  EXPECT_NE(parsed.warnings[0].find("no permissions"), std::string::npos);
  EXPECT_EQ(ft::platform::sanitize_output(parsed.warnings[0]), parsed.warnings[0]);
}

TEST(ParseFastbootDevices, WarnsOnUnknownState) {
  auto result = parse_fastboot_devices(read_fixture("fastboot_devices_unknown_state.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.devices.size(), 2u);
  EXPECT_EQ(parsed.devices[1].state, DeviceState::Unknown);
  EXPECT_EQ(parsed.devices[1].raw_state, "mystery");
  ASSERT_EQ(parsed.warnings.size(), 1u);
  EXPECT_NE(parsed.warnings[0].find("mystery"), std::string::npos);
}

TEST(ParseAdbDevices, AbbreviatesLongTokensAtUtf8Boundary) {
  std::string long_token;
  for (int i = 0; i < 70; ++i) {
    long_token += "中";
  }
  auto result =
      parse_adb_devices("List of devices attached\nSERIAL\tdevice " + long_token + "\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().devices.size(), 1u);
  ASSERT_EQ(result.value().warnings.size(), 1u);
  EXPECT_EQ(ft::platform::sanitize_output(result.value().warnings[0]), result.value().warnings[0]);
  EXPECT_NE(result.value().warnings[0].find("ignoring unexpected token"), std::string::npos);
}

TEST(ParseGetvar, ParsesFixtureAndPreservesColons) {
  auto result = parse_getvar(read_fixture("getvar.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& parsed = result.value();
  ASSERT_EQ(parsed.entries.size(), 6u);
  EXPECT_TRUE(parsed.warnings.empty());
  EXPECT_EQ(parsed.entries[0].key, "current-slot");
  EXPECT_EQ(parsed.entries[0].value, "a");
  EXPECT_EQ(parsed.entries[1].key, "slot-count");
  EXPECT_EQ(parsed.entries[1].value, "2");
  EXPECT_EQ(parsed.entries[2].key, "serialno");
  EXPECT_EQ(parsed.entries[2].value, "0123456789");
  EXPECT_EQ(parsed.entries[3].key, "partition-size:boot_a");
  EXPECT_EQ(parsed.entries[3].value, "0x4000000");
  EXPECT_EQ(getvar_value(parsed, "product"), "foo:bar");
  EXPECT_EQ(getvar_value(parsed, "hw-revision"), "");
}

TEST(ParseGetvar, AcceptsBareKeyValue) {
  auto result = parse_getvar("current-slot: a\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().entries.size(), 1u);
  EXPECT_EQ(result.value().entries[0].key, "current-slot");
  EXPECT_EQ(result.value().entries[0].value, "a");
}

TEST(ParseGetvar, WarnsOnUnrecognizedLine) {
  auto result = parse_getvar("(bootloader) current-slot: a\nnoise without colon\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().entries.size(), 1u);
  ASSERT_EQ(result.value().warnings.size(), 1u);
  EXPECT_NE(result.value().warnings[0].find("line 2"), std::string::npos);
}

TEST(ParseGetvar, SkipsFastbootWaitingLine) {
  auto result = parse_getvar(
      "< waiting for R58M123456A>\n"
      "(bootloader) current-slot: a\n"
      "Finished. Total time: 0.001s\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().entries.size(), 1u);
  EXPECT_EQ(result.value().entries[0].key, "current-slot");
  EXPECT_TRUE(result.value().warnings.empty());
}

TEST(ParseGetvar, FailsWhenThereAreNoEntries) {
  auto result =
      parse_getvar("FAILED (remote: 'unknown command')\nFinished. Total time: 0.001s\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::ParseError);
  EXPECT_TRUE(error_context_contains(result.error(), "FAILED"));
}

TEST(ParseGetvar, KeepsAllKeyColonKeysAndDuplicates) {
  auto result = parse_getvar(
      "(bootloader) all:\n"
      "(bootloader) has-slot:boot: yes\n"
      "(bootloader) has-slot:boot: yes\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& entries = result.value().entries;
  ASSERT_EQ(entries.size(), 3u);
  EXPECT_EQ(entries[0].key, "all");
  EXPECT_EQ(entries[0].value, "");
  EXPECT_EQ(entries[1].key, "has-slot:boot");
  EXPECT_EQ(entries[1].value, "yes");
  EXPECT_EQ(entries[2].key, "has-slot:boot");
  EXPECT_EQ(entries[2].value, "yes");
}

TEST(ParseGetvar, HandlesCrLfAndBootloaderPrefix) {
  auto result = parse_getvar("(bootloader) slot-count: 2\r\nFinished. Total time: 0.001s\r\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().entries.size(), 1u);
  EXPECT_EQ(result.value().entries[0].key, "slot-count");
  EXPECT_EQ(result.value().entries[0].value, "2");
}
