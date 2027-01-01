#include "cli/reboot_command.h"

#include <iostream>
#include <string>
#include <vector>

#include "cli/operation_support.h"
#include "cli/output.h"
#include "core/error.h"
#include "domain/reboot.h"
#include "services/reboot_service.h"

namespace ft::cli {

int run_reboot(const RebootCommandOptions& options) {
  const auto target = domain::reboot_target_from_token(options.target);
  if (!target) {
    print_error(core::Error{core::ErrorCode::Usage,
                            "invalid reboot target '" + options.target + "'",
                            "use one of: system, recovery, bootloader, fastbootd; "
                            "edl is not supported"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }

  // Dry-run and pre-confirmation output are static previews and do not query
  // the device. Actual execution chooses the command family from the selected
  // device's current mode in RebootService.
  const domain::RebootMode preview_mode =
      *target == domain::RebootTarget::Fastbootd ? domain::RebootMode::Fastboot
                                                 : domain::RebootMode::Adb;
  auto initial_command = domain::build_reboot_command(
      *target, preview_mode, options.tools, options.serial.value_or(std::string{}));
  if (!initial_command.ok()) {
    print_error(initial_command.error(), options.json);
    return core::exit_code_value(initial_command.error().code);
  }
  if (options.dry_run) {
    print_dry_run({initial_command.value()}, options.json);
    return 0;
  }

  const std::string target_device =
      options.serial ? *options.serial : "auto-selected single device";
  const std::vector<std::string> extra_context{
      "reboot target: " + std::string(domain::to_string(*target))};
  const bool can_prompt = !options.json && stdin_is_tty();
  if (!options.yes_i_know && !can_prompt) {
    return safety_refused(options.json, "reboot", target_device, {}, {},
                          initial_command.value().risk_note, std::nullopt, extra_context);
  }
  if (!options.json) {
    print_operation_risk(target_device, initial_command.value().risk_note, std::nullopt,
                         extra_context);
  }
  bool confirmed = options.yes_i_know;
  if (!confirmed && !confirm_interactively()) {
    return safety_refused(options.json, "reboot", target_device, {}, {},
                          initial_command.value().risk_note, std::nullopt, extra_context);
  }

  services::RebootService service;
  services::RebootRequest prepare_request;
  prepare_request.serial = options.serial;
  prepare_request.target = *target;
  auto prepared = service.prepare_reboot(prepare_request, options.tools, observation_process());
  if (!prepared.ok()) {
    print_error(prepared.error(), options.json);
    return core::exit_code_value(prepared.error().code);
  }

  const std::string selected_serial = prepared.value().device.serial;
  if (!options.json && !options.serial) {
    std::cerr << "ft: selected target: " << sanitize_display(selected_serial) << '\n';
  }
  if (!options.json) {
    std::cerr << "ft: rebooting device '" << sanitize_display(selected_serial) << "' to '"
              << domain::to_string(*target) << "'...\n";
  }

  services::RebootRequest request;
  request.serial = selected_serial;
  request.target = *target;
  request.confirmed = true;
  request.confirmation_token = services::reboot_confirmation_token(selected_serial, *target);
  auto result = service.reboot(request, options.tools, operation_processes());
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  RebootOutput output;
  output.serial = selected_serial;
  output.target = std::string(domain::to_string(*target));
  output.risk_note = prepared.value().command.risk_note;
  print_reboot_result(output, options.json);
  return 0;
}

}  // namespace ft::cli
