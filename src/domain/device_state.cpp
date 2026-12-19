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
  if (devices.empty()) {
    return core::Error{core::ErrorCode::NoDevice, "no devices detected",
                       "connect a device and check USB debugging/authorization", {}};
  }
  if (serial.has_value()) {
    if (const DeviceGroup* device = find_device(devices, *serial)) {
      return *device;
    }
    return core::Error{core::ErrorCode::DeviceNotFound,
                       "device '" + *serial + "' was not found",
                       "check the serial or reconnect the device",
                       {detected_serials(devices)}};
  }
  if (devices.size() > 1u) {
    return core::Error{core::ErrorCode::MultipleDevices,
                       "multiple devices detected; specify --serial",
                       "rerun with --serial <serial>", {detected_serials(devices)}};
  }
  return devices.front();
}

std::vector<DeviceStateChange> DeviceStateMachine::observe(
    const std::vector<DeviceGroup>& devices,
    std::chrono::steady_clock::time_point observed_at) {
  std::vector<DeviceStateChange> changes;
  std::map<std::string, DeviceState> present;
  for (const auto& group : devices) {
    present.emplace(group.serial, group.state);
  }

  for (const auto& group : devices) {
    auto found = entries_.find(group.serial);
    if (found == entries_.end()) {
      Entry entry;
      entry.current = group.state;
      entry.last_known = group.state;
      entry.observed_at = observed_at;
      entries_.emplace(group.serial, std::move(entry));
      changes.push_back(
          DeviceStateChange{group.serial, std::nullopt, group.state, observed_at});
      continue;
    }

    Entry& entry = found->second;
    if (!entry.current.has_value() || *entry.current != group.state) {
      changes.push_back(
          DeviceStateChange{group.serial, entry.current, group.state, observed_at});
    }
    entry.current = group.state;
    entry.last_known = group.state;
    entry.observed_at = observed_at;
  }

  for (auto& [serial, entry] : entries_) {
    if (present.find(serial) != present.end()) {
      continue;
    }
    if (entry.current.has_value()) {
      changes.push_back(DeviceStateChange{serial, entry.current, std::nullopt, observed_at});
      entry.current.reset();
      entry.observed_at = observed_at;
    }
  }
  return changes;
}

std::optional<DeviceState> DeviceStateMachine::state_of(std::string_view serial) const {
  const auto found = entries_.find(std::string(serial));
  if (found == entries_.end()) {
    return std::nullopt;
  }
  return found->second.current;
}

std::optional<DeviceState> DeviceStateMachine::last_known_state_of(
    std::string_view serial) const {
  const auto found = entries_.find(std::string(serial));
  if (found == entries_.end()) {
    return std::nullopt;
  }
  return found->second.last_known;
}

std::optional<std::chrono::steady_clock::time_point> DeviceStateMachine::observed_at(
    std::string_view serial) const {
  const auto found = entries_.find(std::string(serial));
  if (found == entries_.end()) {
    return std::nullopt;
  }
  return found->second.observed_at;
}

bool group_matches(const DeviceGroup& group, DeviceState target) {
  return group.state == target;
}

bool is_fastboot_only(const DeviceGroup& group) {
  return group.has_transport(DeviceTransport::Fastboot) &&
         !group.has_transport(DeviceTransport::Adb);
}

}  // namespace ft::domain
