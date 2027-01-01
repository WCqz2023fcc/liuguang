#include "services/reboot_service.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
#include "domain/device.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

std::optional<core::Error> validate_serial(const std::optional<std::string>& serial) {
  if (!serial || domain::is_valid_serial(*serial)) {
    return std::nullopt;
  }
  return core::Error{core::ErrorCode::Usage,
                     "invalid device serial '" + *serial + "'",
                     "use visible ASCII without whitespace"};
}

std::vector<std::string> request_context(const std::optional<std::string>& serial,
                                         domain::RebootTarget target) {
  std::vector<std::string> context;
  context.emplace_back("target: " + std::string(domain::to_string(target)));
  if (serial) {
    context.emplace_back("serial: " + *serial);
  }
  return context;
}

std::vector<std::string> device_context(const domain::DeviceGroup& device,
                                        domain::RebootTarget target) {
  std::vector<std::string> context = request_context(device.serial, target);
  for (const auto& observation : device.observations) {
    std::string line = "observed: ";
    line += domain::to_string(observation.transport);
    line += "=";
    line += domain::to_string(observation.state);
    if (!observation.raw_state.empty()) {
      line += " (raw=";
      line += observation.raw_state;
      line += ")";
    }
    context.push_back(std::move(line));
  }
  return context;
}

core::Error unconfirmed_error(const RebootRequest& request) {
  return core::Error{core::ErrorCode::SafetyRefused,
                     "reboot to '" + std::string(domain::to_string(request.target)) +
                         "' was not confirmed",
                     "review the risk note and pass --yes-i-know (or confirm interactively)",
                     request_context(request.serial, request.target)};
}

core::Error token_mismatch_error(const std::string& serial, domain::RebootTarget target) {
  return core::Error{core::ErrorCode::SafetyRefused,
                     "confirmation token does not match this reboot",
                     "regenerate the confirmation for the selected device and reboot target",
                     request_context(serial, target)};
}

std::string_view tool_name(domain::RebootMode mode) {
  return mode == domain::RebootMode::Fastboot ? "fastboot" : "adb";
}

std::string_view path_option(domain::RebootMode mode) {
  return mode == domain::RebootMode::Fastboot ? "--fastboot-path" : "--adb-path";
}

}  // namespace

std::string reboot_confirmation_token(std::string_view serial, domain::RebootTarget target) {
  std::string material = "ft-confirmation-v1\nreboot\n";
  material += serial;
  material.push_back('\n');
  material += domain::to_string(target);
  material.push_back('\n');
  return core::sha256_hex(material);
}

RebootService::RebootService(platform::Runner runner)
    : runner_(std::move(runner)), device_service_(runner_) {}

core::Result<PreparedReboot> RebootService::prepare_reboot(
    const RebootRequest& request, const domain::ToolPaths& tools,
    const platform::ProcessOptions& observe_process) const {
  if (request.target == domain::RebootTarget::Edl) {
    return domain::edl_reboot_unsupported_error();
  }
  if (const auto invalid = validate_serial(request.serial)) {
    return *invalid;
  }

  auto selected = device_service_.select(request.serial, tools, observe_process);
  if (!selected.ok()) {
    return selected.error();
  }
  const domain::DeviceGroup& device = selected.value();
  if (device.state == domain::DeviceState::Unauthorized) {
    return core::Error{core::ErrorCode::Unauthorized,
                       "device '" + device.serial + "' is unauthorized",
                       "authorize USB debugging on the device and retry",
                       device_context(device, request.target)};
  }
  if (device.state == domain::DeviceState::Offline) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + device.serial + "' is offline",
                       "reconnect the device and retry",
                       device_context(device, request.target)};
  }

  const bool adb_ready =
      (device.state == domain::DeviceState::AdbDevice ||
       device.state == domain::DeviceState::Recovery ||
       device.state == domain::DeviceState::Sideload) &&
      device.find(domain::DeviceTransport::Adb) != nullptr;
  const bool fastboot_ready =
      (device.state == domain::DeviceState::Fastboot ||
       device.state == domain::DeviceState::Fastbootd) &&
      device.find(domain::DeviceTransport::Fastboot) != nullptr;
  if (!adb_ready && !fastboot_ready) {
    return core::Error{core::ErrorCode::WrongDeviceState,
                       "device '" + device.serial + "' is in state '" +
                           std::string(domain::to_string(device.state)) +
                           "', not in a rebootable ADB or fastboot state",
                       "connect the device with USB debugging authorized, or boot it "
                       "into the bootloader/fastboot",
                       device_context(device, request.target)};
  }
  const domain::RebootMode mode =
      fastboot_ready ? domain::RebootMode::Fastboot : domain::RebootMode::Adb;

  auto command =
      domain::build_reboot_command(request.target, mode, tools, device.serial);
  if (!command.ok()) {
    return command.error();
  }

  PreparedReboot prepared;
  prepared.device = device;
  prepared.command = command.take();
  prepared.mode = mode;
  return prepared;
}

core::Result<void> RebootService::reboot(const RebootRequest& request,
                                         const domain::ToolPaths& tools,
                                         const OperationProcessOptions& processes) const {
  if (request.target == domain::RebootTarget::Edl) {
    return domain::edl_reboot_unsupported_error();
  }
  if (!request.confirmed || request.confirmation_token.empty()) {
    return unconfirmed_error(request);
  }

  auto prepared = prepare_reboot(request, tools, processes.observe);
  if (!prepared.ok()) {
    return prepared.error();
  }
  const std::string expected =
      reboot_confirmation_token(prepared.value().device.serial, request.target);
  if (request.confirmation_token != expected) {
    return token_mismatch_error(prepared.value().device.serial, request.target);
  }

  auto run = run_tool(runner_, prepared.value().command.argv, processes.execute,
                      tool_name(prepared.value().mode),
                      path_option(prepared.value().mode));
  if (!run.ok()) {
    return run.error();
  }
  return {};
}

}  // namespace ft::services
