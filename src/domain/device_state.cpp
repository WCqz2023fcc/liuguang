#include "domain/device_state.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include "core/error.h"

namespace ft::domain {
namespace {

DeviceState effective_state(const std::vector<Device>& observations) {
  if (observations.empty()) {
    return DeviceState::Unknown;
  }
  const DeviceState state = observations.front().state;
  for (const auto& observation : observations) {
    if (observation.state != state) {
      return DeviceState::Unknown;
    }
  }
  return state;
}

std::string detected_serials(const std::vector<DeviceGroup>& devices) {
  std::vector<std::string> serials;
  serials.reserve(devices.size());
  for (const auto& device : devices) {
    serials.push_back(device.serial);
  }
  std::sort(serials.begin(), serials.end());
  std::string out = "detected:";
  for (const auto& serial : serials) {
    out += " " + serial;
  }
  return out;
}

}  // namespace

bool DeviceGroup::has_transport(DeviceTransport transport) const {
  return find(transport) != nullptr;
}

const Device* DeviceGroup::find(DeviceTransport transport) const {
  for (const auto& observation : observations) {
    if (observation.transport == transport) {
      return &observation;
    }
  }
  return nullptr;
}

DeviceGroupResult group_devices(const std::vector<Device>& observations) {
  DeviceGroupResult result;
  std::map<std::string, std::size_t> index_by_serial;

  for (const auto& observation : observations) {
    const auto found = index_by_serial.find(observation.serial);
    if (found == index_by_serial.end()) {
      DeviceGroup group;
      group.serial = observation.serial;
      group.observations.push_back(observation);
      index_by_serial.emplace(observation.serial, result.devices.size());
      result.devices.push_back(std::move(group));
      continue;
    }

    DeviceGroup& group = result.devices[found->second];
    const bool had_adb = group.has_transport(DeviceTransport::Adb);
    const bool had_fastboot = group.has_transport(DeviceTransport::Fastboot);
    group.observations.push_back(observation);
    const bool has_adb = had_adb || observation.transport == DeviceTransport::Adb;
    const bool has_fastboot = had_fastboot || observation.transport == DeviceTransport::Fastboot;
    if (has_adb && has_fastboot && !(had_adb && had_fastboot)) {
      result.warnings.push_back("serial '" + group.serial +
                                "' is reported by both adb and fastboot");
    }
  }

  for (auto& group : result.devices) {
    group.state = effective_state(group.observations);
  }
  return result;
}

const DeviceGroup* find_device(const std::vector<DeviceGroup>& devices, std::string_view serial) {
  for (const auto& device : devices) {
    if (device.serial == serial) {
      return &device;
    }
  }
  return nullptr;
}

core::Result<DeviceGroup> select_device(const std::vector<DeviceGroup>& devices,
                                        const std::optional<std::string>& serial) {
  if (serial.has_value()) {
    if (const DeviceGroup* device = find_device(devices, *serial)) {
      return *device;
    }
    return core::Error{core::ExitCode::DeviceNotFound,
                       "device '" + *serial + "' was not found",
                       devices.empty() ? std::string{} : detected_serials(devices)};
  }

  if (devices.empty()) {
    return core::Error{core::ExitCode::DeviceNotFound, "no devices detected", ""};
  }
  if (devices.size() > 1u) {
    return core::Error{core::ExitCode::MultipleDevices,
                       "multiple devices detected; specify --serial", detected_serials(devices)};
  }
  return devices.front();
}

bool group_matches(const DeviceGroup& group, DeviceState target) {
  return group.state == target;
}

bool is_fastboot_only(const DeviceGroup& group) {
  return group.has_transport(DeviceTransport::Fastboot) &&
         !group.has_transport(DeviceTransport::Adb);
}

}  // namespace ft::domain
