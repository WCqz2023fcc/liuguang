#pragma once

#include <map>
#include <string>
#include <string_view>

namespace ft::domain {

enum class DeviceState {
  Unknown,
  Offline,
  Unauthorized,
  Authorizing,
  AdbDevice,
  Recovery,
  Sideload,
  Fastboot,
  Fastbootd,
  Host,
};

enum class DeviceTransport {
  Adb,
  Fastboot,
};

struct Device {
  std::string serial;
  DeviceState state = DeviceState::Unknown;
  // The state token exactly as reported by the tool. Kept for diagnostics when
  // the token is not recognized or when adb reports "no permissions".
  std::string raw_state;
  DeviceTransport transport = DeviceTransport::Adb;
  // Extra columns from `adb devices -l` / `fastboot devices -l`, such as
  // product:..., model:..., transport_id:... and usb:...
  std::map<std::string, std::string> properties;
};

// Canonical display/JSON names: unknown, offline, unauthorized, authorizing,
// device, recovery, sideload, fastboot, fastbootd, host.
std::string_view to_string(DeviceState state);
std::string_view to_string(DeviceTransport transport);

// Map a state token from adb/fastboot output. Unrecognized tokens return
// DeviceState::Unknown.
DeviceState device_state_from_token(std::string_view token);

// True for non-empty visible ASCII without whitespace (the serial form passed
// to adb/fastboot as -s <serial>).
bool is_valid_serial(std::string_view serial);

}  // namespace ft::domain
