#include "cli/restore_command.h"

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cli/operation_support.h"
#include "cli/output.h"
#include "core/error.h"
#include "services/backup_service.h"
#include "services/flash_service.h"

namespace ft::cli {
namespace {

int finish_restore(const RestoreCommandOptions& options, services::FlashService& service,
                   const services::VerifyResult& verified,
                   const services::PreparedOperation& prepared) {
  services::OperationProcessOptions processes = operation_processes();
  services::FlashRequest request;
  request.serial = prepared.device.serial;
  request.partition = verified.partition;
  request.image = options.image;
  request.confirmed = true;
  request.confirmation_token =
      services::flash_confirmation_token(prepared.device.serial, verified.partition,
                                         *prepared.image_fingerprint);
  auto result = service.flash(request, options.tools, processes);
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  OperationOutput output;
  output.operation = "restore";
  output.serial = prepared.device.serial;
  output.partition = verified.partition;
  output.image = options.image.string();
  output.image_size = prepared.image_fingerprint->size;
  output.image_sha256 = prepared.image_fingerprint->sha256;
  output.risk_note = prepared.command.risk_note;
  print_operation_result(output, options.json);
  return 0;
}

}  // namespace

int run_restore(const RestoreCommandOptions& options) {
  services::BackupService backup_service;
  auto verified = backup_service.verify(options.image);
  if (!verified.ok()) {
    print_error(verified.error(), options.json);
    return core::exit_code_value(verified.error().code);
  }

  domain::FastbootCommandBuilder builder(options.tools.fastboot);
  if (options.serial) {
    builder.serial(*options.serial);
  }
  auto initial_command = builder.flash(verified.value().partition, options.image);
  if (!initial_command.ok()) {
    print_error(initial_command.error(), options.json);
    return core::exit_code_value(initial_command.error().code);
  }

  if (options.dry_run) {
    print_dry_run({initial_command.value()}, options.json);
    return 0;
  }

  const std::vector<std::string> extra_context{
      "manifest: " + verified.value().manifest.string(),
      "backup source serial: " + verified.value().serial};

  const bool can_prompt = !options.json && stdin_is_tty();
  const std::string target =
      options.serial ? *options.serial : "auto-selected single fastboot device";
  if (!options.yes_i_know && !can_prompt) {
    return safety_refused(options.json, "restore", target, verified.value().partition,
                          options.image.string(), initial_command.value().risk_note,
                          verified.value().fingerprint, extra_context);
  }
  if (!options.json) {
    print_operation_risk(target, initial_command.value().risk_note,
                         verified.value().fingerprint, extra_context);
  }
  bool confirmed = options.yes_i_know;
  if (!confirmed && !confirm_interactively()) {
    return safety_refused(options.json, "restore", target, verified.value().partition,
                          options.image.string(), initial_command.value().risk_note,
                          verified.value().fingerprint, extra_context);
  }

  services::FlashService service;
  services::FlashRequest prepare_request;
  prepare_request.serial = options.serial;
  prepare_request.partition = verified.value().partition;
  prepare_request.image = options.image;
  auto prepared =
      service.prepare_flash(prepare_request, options.tools, observation_process());
  if (!prepared.ok()) {
    print_error(prepared.error(), options.json);
    return core::exit_code_value(prepared.error().code);
  }
  if (!prepared.value().image_fingerprint.has_value() ||
      prepared.value().image_fingerprint->sha256 != verified.value().fingerprint.sha256) {
    const core::Error error{core::ErrorCode::IoError,
                            "backup image changed after verification",
                            "rerun restore; the image no longer matches its manifest", {}};
    print_error(error, options.json);
    return core::exit_code_value(error.code);
  }

  if (!options.json && !options.serial) {
    std::cerr << "ft: selected target: " << sanitize_display(prepared.value().device.serial)
              << '\n';
  }

  if (!options.json) {
    std::cerr << "ft: restoring '" << sanitize_display(options.image.string())
              << "' to partition '" << sanitize_display(verified.value().partition)
              << "'...\n";
  }
  return finish_restore(options, service, verified.value(), prepared.value());
}

}  // namespace ft::cli
