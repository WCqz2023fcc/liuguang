#include "cli/flash_command.h"

#include <iostream>
#include <optional>
#include <string>
#include <utility>

#include "cli/operation_support.h"
#include "cli/output.h"
#include "core/error.h"
#include "core/sha256.h"
#include "services/flash_service.h"

namespace ft::cli {
namespace {

int finish_flash(const FlashCommandOptions& options, services::FlashService& service,
                 const services::PreparedOperation& prepared) {
  services::OperationProcessOptions processes = operation_processes();
  services::FlashRequest request;
  request.serial = prepared.device.serial;
  request.partition = options.partition;
  request.image = options.image;
  request.confirmed = true;
  request.confirmation_token =
      services::flash_confirmation_token(prepared.device.serial, options.partition,
                                         *prepared.image_fingerprint);
  auto result = service.flash(request, options.tools, processes);
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  OperationOutput output;
  output.operation = "flash";
  output.serial = prepared.device.serial;
  output.partition = options.partition;
  output.image = options.image.string();
  output.image_size = prepared.image_fingerprint->size;
  output.image_sha256 = prepared.image_fingerprint->sha256;
  output.risk_note = prepared.command.risk_note;
  print_operation_result(output, options.json);
  return 0;
}

int finish_erase(const EraseCommandOptions& options, services::FlashService& service,
                 const services::PreparedOperation& prepared) {
  services::OperationProcessOptions processes = operation_processes();
  services::EraseRequest request;
  request.serial = prepared.device.serial;
  request.partition = options.partition;
  request.confirmed = true;
  request.confirmation_token =
      services::erase_confirmation_token(prepared.device.serial, options.partition);
  auto result = service.erase(request, options.tools, processes);
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  OperationOutput output;
  output.operation = "erase";
  output.serial = prepared.device.serial;
  output.partition = options.partition;
  output.risk_note = prepared.command.risk_note;
  print_operation_result(output, options.json);
  return 0;
}

}  // namespace

int run_flash(const FlashCommandOptions& options) {
  domain::FastbootCommandBuilder builder(options.tools.fastboot);
  if (options.serial) {
    builder.serial(*options.serial);
  }
  auto initial_command = builder.flash(options.partition, options.image);
  if (!initial_command.ok()) {
    print_error(initial_command.error(), options.json);
    return core::exit_code_value(initial_command.error().code);
  }

  if (options.dry_run) {
    print_dry_run({initial_command.value()}, options.json);
    return 0;
  }

  const bool can_prompt = !options.json && stdin_is_tty();
  const std::string target =
      options.serial ? *options.serial : "auto-selected single fastboot device";
  if (!options.yes_i_know && !can_prompt) {
    return safety_refused(options.json, "flash", target, options.partition,
                          options.image.string(), initial_command.value().risk_note,
                          std::nullopt);
  }

  auto local_fingerprint = core::fingerprint_file(options.image);
  if (!local_fingerprint.ok()) {
    print_error(local_fingerprint.error(), options.json);
    return core::exit_code_value(local_fingerprint.error().code);
  }
  if (!options.json) {
    print_operation_risk(target, initial_command.value().risk_note,
                         local_fingerprint.value());
  }
  bool confirmed = options.yes_i_know;
  if (!confirmed && !confirm_interactively()) {
    return safety_refused(options.json, "flash", target, options.partition,
                          options.image.string(), initial_command.value().risk_note,
                          local_fingerprint.value());
  }

  services::FlashService service;
  services::FlashRequest prepare_request;
  prepare_request.serial = options.serial;
  prepare_request.partition = options.partition;
  prepare_request.image = options.image;
  auto prepared = service.prepare_flash(prepare_request, options.tools, observation_process());
  if (!prepared.ok()) {
    print_error(prepared.error(), options.json);
    return core::exit_code_value(prepared.error().code);
  }
  if (!prepared.value().image_fingerprint.has_value() ||
      prepared.value().image_fingerprint->sha256 != local_fingerprint.value().sha256) {
    const core::Error error{core::ErrorCode::IoError, "image changed after confirmation",
                            "rerun the command and confirm the new image", {}};
    print_error(error, options.json);
    return core::exit_code_value(error.code);
  }
  if (!options.json && !options.serial) {
    std::cerr << "ft: selected target: " << sanitize_display(prepared.value().device.serial)
              << '\n';
  }
  if (!options.json) {
    std::cerr << "ft: flashing '" << sanitize_display(options.image.string()) << "' to partition '"
              << sanitize_display(options.partition) << "'...\n";
  }
  return finish_flash(options, service, prepared.value());
}

int run_erase(const EraseCommandOptions& options) {
  domain::FastbootCommandBuilder builder(options.tools.fastboot);
  if (options.serial) {
    builder.serial(*options.serial);
  }
  auto initial_command = builder.erase(options.partition);
  if (!initial_command.ok()) {
    print_error(initial_command.error(), options.json);
    return core::exit_code_value(initial_command.error().code);
  }

  if (options.dry_run) {
    print_dry_run({initial_command.value()}, options.json);
    return 0;
  }

  const bool can_prompt = !options.json && stdin_is_tty();
  const std::string target =
      options.serial ? *options.serial : "auto-selected single fastboot device";
  if (!options.yes_i_know && !can_prompt) {
    return safety_refused(options.json, "erase", target, options.partition, {},
                          initial_command.value().risk_note, std::nullopt);
  }
  if (!options.json) {
    print_operation_risk(target, initial_command.value().risk_note, std::nullopt);
  }
  bool confirmed = options.yes_i_know;
  if (!confirmed && !confirm_interactively()) {
    return safety_refused(options.json, "erase", target, options.partition, {},
                          initial_command.value().risk_note, std::nullopt);
  }

  services::FlashService service;
  services::EraseRequest prepare_request;
  prepare_request.serial = options.serial;
  prepare_request.partition = options.partition;
  auto prepared = service.prepare_erase(prepare_request, options.tools, observation_process());
  if (!prepared.ok()) {
    print_error(prepared.error(), options.json);
    return core::exit_code_value(prepared.error().code);
  }
  if (!options.json && !options.serial) {
    std::cerr << "ft: selected target: " << sanitize_display(prepared.value().device.serial)
              << '\n';
  }
  if (!options.json) {
    std::cerr << "ft: erasing partition '" << sanitize_display(options.partition) << "'...\n";
  }
  return finish_erase(options, service, prepared.value());
}
}  // namespace ft::cli
