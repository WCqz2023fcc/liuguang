#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device_state.h"
#include "domain/reboot.h"
#include "platform/process.h"
#include "services/device_service.h"
#include "services/operation_process.h"

namespace ft::services {

struct RebootRequest {
  std::optional<std::string> serial;
  domain::RebootTarget target = domain::RebootTarget::System;
  bool confirmed = false;
  std::string confirmation_token;
};

struct PreparedReboot {
  domain::DeviceGroup device;
  domain::Command command;
  domain::RebootMode mode = domain::RebootMode::Adb;
};

// Deterministic confirmation token bound to the target and selected serial.
std::string reboot_confirmation_token(std::string_view serial, domain::RebootTarget target);

class RebootService {
 public:
  explicit RebootService(platform::Runner runner = platform::run);

  // Read-only precheck: selects exactly one device, chooses the command family
  // from its current ADB or Fastboot mode, and builds the command. EDL returns
  // a Usage error.
  [[nodiscard]] core::Result<PreparedReboot> prepare_reboot(
      const RebootRequest& request, const domain::ToolPaths& tools,
      const platform::ProcessOptions& observe_process) const;

  // Requires confirmed == true and a matching token. The target is selected
  // and checked again before the reboot command is run.
  [[nodiscard]] core::Result<void> reboot(
      const RebootRequest& request, const domain::ToolPaths& tools,
      const OperationProcessOptions& processes) const;

 private:
  platform::Runner runner_;
  DeviceService device_service_;
};

}  // namespace ft::services
