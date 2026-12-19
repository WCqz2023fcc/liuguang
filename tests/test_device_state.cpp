#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/error.h"
#include "domain/device_state.h"
#include "test_util.h"

using namespace ft::domain;
using ft::core::ErrorCode;

namespace {

Device make_device(std::string serial, DeviceTransport transport, DeviceState state) {
  Device device;
  device.serial = std::move(serial);
  device.transport = transport;
  device.state = state;
  device.raw_state = std::string(to_string(state));
  return device;
}

std::vector<DeviceGroup> make_groups() {
  std::vector<Device> observations{
      make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice),
      make_device("B", DeviceTransport::Adb, DeviceState::Offline),
  };
  return group_devices(observations).devices;
}

}  // namespace

TEST(DeviceGroup, GroupsDifferentSerialsInOrder) {
  const auto result = group_devices({
      make_device("R58", DeviceTransport::Adb, DeviceState::AdbDevice),
      make_device("ZY", DeviceTransport::Fastboot, DeviceState::Fastboot),
  });
  ASSERT_EQ(result.devices.size(), 2u);
  EXPECT_EQ(result.devices[0].serial, "R58");
  EXPECT_EQ(result.devices[0].state, DeviceState::AdbDevice);
  EXPECT_EQ(result.devices[1].serial, "ZY");
  EXPECT_EQ(result.devices[1].state, DeviceState::Fastboot);
  EXPECT_TRUE(result.warnings.empty());
}

TEST(DeviceGroup, MergesSerialSeenByBothTransportsAndWarns) {
  const auto result = group_devices({
      make_device("R58", DeviceTransport::Adb, DeviceState::AdbDevice),
      make_device("R58", DeviceTransport::Fastboot, DeviceState::Fastboot),
      make_device("ZY", DeviceTransport::Fastboot, DeviceState::Fastboot),
  });
  ASSERT_EQ(result.devices.size(), 2u);
  const DeviceGroup& group = result.devices[0];
  EXPECT_EQ(group.serial, "R58");
  ASSERT_EQ(group.observations.size(), 2u);
  EXPECT_TRUE(group.has_transport(DeviceTransport::Adb));
  EXPECT_TRUE(group.has_transport(DeviceTransport::Fastboot));
  EXPECT_EQ(group.state, DeviceState::Unknown);
  EXPECT_FALSE(is_fastboot_only(group));
  ASSERT_EQ(result.warnings.size(), 1u);
  EXPECT_NE(result.warnings[0].find("R58"), std::string::npos);
  EXPECT_NE(result.warnings[0].find("both adb and fastboot"), std::string::npos);

  EXPECT_TRUE(is_fastboot_only(result.devices[1]));
}

TEST(DeviceGroup, FastbootOnlyIsReadyForFastbootTransition) {
  const auto result = group_devices({
      make_device("ZY", DeviceTransport::Fastboot, DeviceState::Fastboot),
  });
  ASSERT_EQ(result.devices.size(), 1u);
  EXPECT_TRUE(is_fastboot_only(result.devices[0]));
}

TEST(DeviceGroup, MatchesEffectiveStateOnly) {
  const auto conflicting = group_devices({
      make_device("R58", DeviceTransport::Adb, DeviceState::AdbDevice),
      make_device("R58", DeviceTransport::Fastboot, DeviceState::Fastboot),
  });
  ASSERT_EQ(conflicting.devices.size(), 1u);
  const DeviceGroup& mixed = conflicting.devices[0];
  EXPECT_EQ(mixed.state, DeviceState::Unknown);
  EXPECT_FALSE(group_matches(mixed, DeviceState::AdbDevice));
  EXPECT_FALSE(group_matches(mixed, DeviceState::Fastboot));

  const auto adb_only = group_devices({
      make_device("R58", DeviceTransport::Adb, DeviceState::AdbDevice),
  });
  ASSERT_EQ(adb_only.devices.size(), 1u);
  EXPECT_TRUE(group_matches(adb_only.devices[0], DeviceState::AdbDevice));
  EXPECT_FALSE(group_matches(adb_only.devices[0], DeviceState::Recovery));
}

TEST(DeviceSelection, NoDevicesIsNoDevice) {
  const auto result = select_device({}, std::nullopt);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::NoDevice);
  EXPECT_NE(result.error().message.find("no devices"), std::string::npos);
}

TEST(DeviceSelection, NoDevicesWithSerialIsStillNoDevice) {
  const auto result = select_device({}, std::string("SERIAL"));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::NoDevice);
}

TEST(DeviceSelection, SingleDeviceIsSelectedWithoutSerial) {
  const auto grouped = group_devices(
      {make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)});
  const auto result = select_device(grouped.devices, std::nullopt);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().serial, "A");
}

TEST(DeviceSelection, MultipleDevicesRequireSerial) {
  const auto groups = make_groups();
  const auto result = select_device(groups, std::nullopt);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::MultipleDevices);
  EXPECT_NE(result.error().message.find("--serial"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "A"));
  EXPECT_TRUE(error_context_contains(result.error(), "B"));
}

TEST(DeviceSelection, ExplicitSerialSelectsMatchingDevice) {
  const auto groups = make_groups();
  const auto result = select_device(groups, std::string("B"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().serial, "B");
  EXPECT_EQ(result.value().state, DeviceState::Offline);
}

TEST(DeviceSelection, MissingSerialIsDeviceNotFoundWithAvailableList) {
  const auto groups = make_groups();
  const auto result = select_device(groups, std::string("MISSING"));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::DeviceNotFound);
  EXPECT_NE(result.error().message.find("MISSING"), std::string::npos);
  EXPECT_TRUE(error_context_contains(result.error(), "A"));
  EXPECT_TRUE(error_context_contains(result.error(), "B"));
}

TEST(DeviceSelection, FindDeviceReturnsNullWhenAbsent) {
  const auto groups = make_groups();
  ASSERT_NE(find_device(groups, "A"), nullptr);
  EXPECT_EQ(find_device(groups, "A")->serial, "A");
  EXPECT_EQ(find_device(groups, "MISSING"), nullptr);
}

TEST(DeviceSerial, ValidatesVisibleAsciiWithoutWhitespace) {
  EXPECT_TRUE(is_valid_serial("SERIAL123"));
  EXPECT_TRUE(is_valid_serial("192.168.1.5:5555"));
  EXPECT_FALSE(is_valid_serial(""));
  EXPECT_FALSE(is_valid_serial("A B"));
  EXPECT_FALSE(is_valid_serial("A\tB"));
  EXPECT_FALSE(is_valid_serial("A\x7f"));
  EXPECT_FALSE(is_valid_serial("A\xC3\xA9"));
}

TEST(DeviceStateMachine, TracksAuthorizationCycle) {
  DeviceStateMachine machine;
  const auto t0 = std::chrono::steady_clock::time_point{std::chrono::milliseconds{1000}};
  const auto t1 = t0 + std::chrono::milliseconds{100};

  auto changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t0);
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].serial, "A");
  EXPECT_FALSE(changes[0].previous.has_value());
  ASSERT_TRUE(changes[0].current.has_value());
  EXPECT_EQ(*changes[0].current, DeviceState::AdbDevice);
  EXPECT_EQ(changes[0].observed_at, t0);
  EXPECT_EQ(machine.state_of("A"), DeviceState::AdbDevice);

  changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::Unauthorized)}).devices,
      t1);
  ASSERT_EQ(changes.size(), 1u);
  ASSERT_TRUE(changes[0].previous.has_value());
  EXPECT_EQ(*changes[0].previous, DeviceState::AdbDevice);
  ASSERT_TRUE(changes[0].current.has_value());
  EXPECT_EQ(*changes[0].current, DeviceState::Unauthorized);
  EXPECT_EQ(machine.state_of("A"), DeviceState::Unauthorized);
  EXPECT_EQ(machine.observed_at("A"), t1);

  changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t1 + std::chrono::milliseconds{100});
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].previous, DeviceState::Unauthorized);
  EXPECT_EQ(changes[0].current, DeviceState::AdbDevice);
}

TEST(DeviceStateMachine, TracksTypicalFastbootTransitions) {
  DeviceStateMachine machine;
  const auto t0 = std::chrono::steady_clock::time_point{std::chrono::milliseconds{2000}};

  machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t0);
  auto changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Fastboot, DeviceState::Fastboot)}).devices,
      t0 + std::chrono::milliseconds{100});
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].previous, DeviceState::AdbDevice);
  EXPECT_EQ(changes[0].current, DeviceState::Fastboot);

  changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Fastboot, DeviceState::Fastbootd)}).devices,
      t0 + std::chrono::milliseconds{200});
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].previous, DeviceState::Fastboot);
  EXPECT_EQ(changes[0].current, DeviceState::Fastbootd);

  changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t0 + std::chrono::milliseconds{300});
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].previous, DeviceState::Fastbootd);
  EXPECT_EQ(changes[0].current, DeviceState::AdbDevice);
}

TEST(DeviceStateMachine, ReportsDisappearanceAndKeepsLastKnownState) {
  DeviceStateMachine machine;
  const auto t0 = std::chrono::steady_clock::time_point{std::chrono::milliseconds{3000}};
  machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t0);

  const auto t1 = t0 + std::chrono::milliseconds{100};
  auto changes = machine.observe({}, t1);
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].previous, DeviceState::AdbDevice);
  EXPECT_FALSE(changes[0].current.has_value());
  EXPECT_FALSE(machine.state_of("A").has_value());
  EXPECT_EQ(machine.last_known_state_of("A"), DeviceState::AdbDevice);
  EXPECT_EQ(machine.observed_at("A"), t1);

  changes = machine.observe(
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices,
      t1 + std::chrono::milliseconds{100});
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_FALSE(changes[0].previous.has_value());
  EXPECT_EQ(changes[0].current, DeviceState::AdbDevice);
}

TEST(DeviceStateMachine, SameStateUpdatesTimeWithoutChange) {
  DeviceStateMachine machine;
  const auto t0 = std::chrono::steady_clock::time_point{std::chrono::milliseconds{4000}};
  const auto groups =
      group_devices({make_device("A", DeviceTransport::Adb, DeviceState::AdbDevice)}).devices;
  machine.observe(groups, t0);
  const auto t1 = t0 + std::chrono::milliseconds{100};
  EXPECT_TRUE(machine.observe(groups, t1).empty());
  EXPECT_EQ(machine.observed_at("A"), t1);
  EXPECT_FALSE(machine.state_of("MISSING").has_value());
  EXPECT_FALSE(machine.last_known_state_of("MISSING").has_value());
}
