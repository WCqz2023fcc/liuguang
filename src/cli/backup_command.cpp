#include "cli/backup_command.h"

#include <chrono>
#include <utility>

#include "cli/output.h"
#include "core/error.h"
#include "platform/process.h"
#include "services/backup_service.h"
#include "services/operation_process.h"

namespace ft::cli {
namespace {

services::OperationProcessOptions operation_processes() {
  services::OperationProcessOptions processes;
  processes.observe.timeout = std::chrono::seconds(10);
  // Fastboot fetch can take a long time for large partitions.
  processes.execute.timeout = std::chrono::milliseconds::zero();
  return processes;
}

}  // namespace

int run_backup(const BackupCommandOptions& options) {
  domain::FastbootCommandBuilder builder(options.tools.fastboot);
  if (options.serial) {
    builder.serial(*options.serial);
  }
  auto initial_command = builder.fetch(options.partition, options.output);
  if (!initial_command.ok()) {
    print_error(initial_command.error(), options.json);
    return core::exit_code_value(initial_command.error().code);
  }
  if (options.dry_run) {
    print_dry_run({initial_command.value()}, options.json);
    return 0;
  }

  services::BackupService service;
  services::BackupRequest request;
  request.serial = options.serial;
  request.partition = options.partition;
  request.image = options.output;
  auto result = service.backup(request, options.tools, operation_processes());
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  BackupOutput output;
  output.serial = result.value().serial;
  output.partition = result.value().partition;
  output.image = result.value().image.string();
  output.manifest = result.value().manifest.string();
  output.image_size = result.value().fingerprint.size;
  output.image_sha256 = result.value().fingerprint.sha256;
  print_backup_result(output, options.json);
  return 0;
}

int run_verify(const VerifyCommandOptions& options) {
  services::BackupService service;
  auto result = service.verify(options.image);
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }

  VerifyOutput output;
  output.image = result.value().image.string();
  output.manifest = result.value().manifest.string();
  output.partition = result.value().partition;
  output.serial = result.value().serial;
  output.image_size = result.value().fingerprint.size;
  output.image_sha256 = result.value().fingerprint.sha256;
  print_verify_result(output, options.json);
  return 0;
}

}  // namespace ft::cli
