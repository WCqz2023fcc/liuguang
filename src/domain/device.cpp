#include "domain/device.h"

namespace ft::domain {

std::string_view to_string(DeviceState state) {
  switch (state) {
    case DeviceState::Unknown:
      return "unknown";
    case DeviceState::Offline:
      return "offline";
    case DeviceState::Unauthorized:
      return "unauthorized";
    case DeviceState::Authorizing:
      return "authorizing";
    case DeviceState::AdbDevice:
      return "device";
    case DeviceState::Recovery:
      return "recovery";
    case DeviceState::Sideload:
      return "sideload";
    case DeviceState::Fastboot:
      return "fastboot";
    case DeviceState::Fastbootd:
      return "fastbootd";
    case DeviceState::Host:
      return "host";
  }
  return "unknown";
}

std::string_view to_string(DeviceTransport transport) {
  switch (transport) {
    case DeviceTransport::Adb:
      return "adb";
    case DeviceTransport::Fastboot:
      return "fastboot";
  }
  return "unknown";
}

bool is_valid_serial(std::string_view serial) {
  if (serial.empty()) {
    return false;
  }
  for (char c : serial) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte < 0x21 || byte > 0x7E) {
      return false;
    }
  }
  return true;
}

DeviceState device_state_from_token(std::string_view token) {
  if (token == "device") {
    return DeviceState::AdbDevice;
  }
  if (token == "offline") {
    return DeviceState::Offline;
  }
  if (token == "unauthorized") {
    return DeviceState::Unauthorized;
  }
  if (token == "authorizing") {
    return DeviceState::Authorizing;
  }
  if (token == "recovery") {
    return DeviceState::Recovery;
  }
  if (token == "sideload") {
    return DeviceState::Sideload;
  }
  if (token == "fastboot" || token == "bootloader") {
    return DeviceState::Fastboot;
  }
  if (token == "fastbootd") {
    return DeviceState::Fastbootd;
  }
  if (token == "host") {
    return DeviceState::Host;
  }
  return DeviceState::Unknown;
}

}  // namespace ft::domain
