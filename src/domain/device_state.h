#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"
#include "domain/device.h"

namespace ft::domain {

struct DeviceGroup {
  std::string serial;
  std::vector<Device> observations;
  // Effective state: the common state when all observations agree, otherwise
  // Unknown (for example when the same serial is reported by both transports).
  DeviceState state = DeviceState::Unknown;

  [[nodiscard]] bool has_transport(DeviceTransport transport) const;
  [[nodiscard]] const Device* find(DeviceTransport transport) const;
};

struct DeviceGroupResult {
  std::vector<DeviceGroup> devices;
  std::vector<std::string> warnings;
};

// Aggregate observations by serial. Observations keep their transport and
// original order. A serial reported by both adb and fastboot is one group with
// a warning; its effective state becomes Unknown unless all observations agree.
DeviceGroupResult group_devices(const std::vector<Device>& observations);

const DeviceGroup* find_device(const std::vector<DeviceGroup>& devices, std::string_view serial);

// Pure selection logic:
// - no devices -> ExitCode::DeviceNotFound
// - explicit serial not found -> ExitCode::DeviceNotFound
// - explicit serial found -> that device
// - no serial and exactly one device -> that device
// - no serial and multiple devices -> ExitCode::MultipleDevices
core::Result<DeviceGroup> select_device(const std::vector<DeviceGroup>& devices,
                                        const std::optional<std::string>& serial);

// True when the group's effective state matches target. A serial reported by
// both transports with conflicting states has effective state Unknown and
// matches no target state.
bool group_matches(const DeviceGroup& group, DeviceState target);

// True when adb no longer reports the serial and fastboot does.
bool is_fastboot_only(const DeviceGroup& group);

}  // namespace ft::domain
