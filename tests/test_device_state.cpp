#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/error.h"
#include "domain/device_state.h"

using namespace ft::domain;
using ft::core::ExitCode;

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

TEST(DeviceSelection, NoDevicesIsDeviceNotFound) {
  const auto result = select_device({}, std::nullopt);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ExitCode::DeviceNotFound);
  EXPECT_NE(result.error().message.find("no devices"), std::string::npos);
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
  EXPECT_EQ(result.error().code, ExitCode::MultipleDevices);
  EXPECT_NE(result.error().message.find("--serial"), std::string::npos);
  EXPECT_NE(result.error().detail.find("A"), std::string::npos);
  EXPECT_NE(result.error().detail.find("B"), std::string::npos);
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
  EXPECT_EQ(result.error().code, ExitCode::DeviceNotFound);
  EXPECT_NE(result.error().message.find("MISSING"), std::string::npos);
  EXPECT_NE(result.error().detail.find("A"), std::string::npos);
  EXPECT_NE(result.error().detail.find("B"), std::string::npos);
}

TEST(DeviceSelection, FindDeviceReturnsNullWhenAbsent) {
  const auto groups = make_groups();
  ASSERT_NE(find_device(groups, "A"), nullptr);
  EXPECT_EQ(find_device(groups, "A")->serial, "A");
  EXPECT_EQ(find_device(groups, "MISSING"), nullptr);
}
