#include "domain/reboot.h"

#include <string>
#include <utility>

namespace ft::domain {

std::string_view to_string(RebootTarget target) {
  switch (target) {
    case RebootTarget::System:
      return "system";
    case RebootTarget::Recovery:
      return "recovery";
    case RebootTarget::Bootloader:
      return "bootloader";
    case RebootTarget::Fastbootd:
      return "fastbootd";
    case RebootTarget::Edl:
      return "edl";
  }
  return "unknown";
}

std::optional<RebootTarget> reboot_target_from_token(std::string_view token) {
  if (token == "system") {
    return RebootTarget::System;
  }
  if (token == "recovery") {
    return RebootTarget::Recovery;
  }
  if (token == "bootloader") {
    return RebootTarget::Bootloader;
  }
  if (token == "fastbootd") {
    return RebootTarget::Fastbootd;
  }
  if (token == "edl") {
    return RebootTarget::Edl;
  }
  return std::nullopt;
}

std::string_view to_string(RebootMode mode) {
  switch (mode) {
    case RebootMode::Adb:
      return "adb";
    case RebootMode::Fastboot:
      return "fastboot";
  }
  return "adb";
}

std::string reboot_risk_note(RebootTarget target) {
  switch (target) {
    case RebootTarget::System:
      return "reboots the device to Android; unsaved data in running apps may be lost and the "
             "USB connection will drop";
    case RebootTarget::Recovery:
      return "reboots the device into recovery; unsaved data in running apps may be lost";
    case RebootTarget::Bootloader:
      return "reboots the device into the bootloader; unsaved data in running apps may be lost";
    case RebootTarget::Fastbootd:
      return "reboots the device into FastbootD; the device must support userspace fastboot";
    case RebootTarget::Edl:
      return "EDL (9008) entry is device-specific and is not supported by this tool";
  }
  return {};
}

core::Error edl_reboot_unsupported_error() {
  return core::Error{
      core::ErrorCode::Usage,
      "EDL (9008) reboot is not supported; no command was run",
      "EDL entry commands differ by device model and SoC; use the model-specific method",
      {"target: edl"}};
}

core::Result<Command> build_reboot_command(RebootTarget target, RebootMode mode,
                                           const ToolPaths& tools,
                                           std::string_view serial) {
  if (target == RebootTarget::Edl) {
    return edl_reboot_unsupported_error();
  }

  Command command;
  if (mode == RebootMode::Fastboot) {
    FastbootCommandBuilder builder(tools.fastboot);
    if (!serial.empty()) {
      builder.serial(std::string(serial));
    }
    switch (target) {
      case RebootTarget::System:
        // Platform-tools rejects "fastboot reboot system"; a plain reboot
        // returns to Android.
        command = builder.reboot();
        break;
      case RebootTarget::Recovery:
        command = builder.reboot("recovery");
        break;
      case RebootTarget::Bootloader:
        command = builder.reboot("bootloader");
        break;
      case RebootTarget::Fastbootd:
        command = builder.reboot("fastboot");
        break;
      case RebootTarget::Edl:
        break;
    }
  } else {
    AdbCommandBuilder builder(tools.adb);
    if (!serial.empty()) {
      builder.serial(std::string(serial));
    }
    switch (target) {
      case RebootTarget::System:
        command = builder.reboot();
        break;
      case RebootTarget::Recovery:
        command = builder.reboot("recovery");
        break;
      case RebootTarget::Bootloader:
        command = builder.reboot("bootloader");
        break;
      case RebootTarget::Fastbootd:
        command = builder.reboot("fastboot");
        break;
      case RebootTarget::Edl:
        break;
    }
  }
  command.risk_note = reboot_risk_note(target);
  return command;
}

}  // namespace ft::domain
