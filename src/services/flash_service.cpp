#include "services/flash_service.h"

#include <string>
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
                                         std::string_view partition,
                                         const std::filesystem::path& image) {
  std::vector<std::string> context;
  if (serial) {
    context.emplace_back("serial: " + *serial);
  }
  context.emplace_back("partition: " + std::string(partition));
  context.emplace_back("image: " + image.string());
  return context;
}

core::Error unconfirmed_error(std::string_view operation,
                              const std::optional<std::string>& serial,
                              std::string_view partition,
                              const std::filesystem::path& image) {
  return core::Error{core::ErrorCode::SafetyRefused,
                     std::string(operation) + " was not confirmed",
                     "review the risk note and pass --yes-i-know (or confirm interactively)",
                     request_context(serial, partition, image)};
}

core::Error token_mismatch_error(std::string_view operation, const std::string& serial,
                                 std::string_view partition,
                                 const std::filesystem::path& image) {
  std::vector<std::string> context;
  context.emplace_back("serial: " + serial);
  context.emplace_back("partition: " + std::string(partition));
  if (!image.empty()) {
    context.emplace_back("image: " + image.string());
  }
  return core::Error{core::ErrorCode::SafetyRefused,
                     "confirmation token does not match this " + std::string(operation),
                     "regenerate the confirmation for the selected device, partition and image",
                     std::move(context)};
}

}  // namespace

std::string flash_confirmation_token(std::string_view serial, std::string_view partition,
                                     const core::FileFingerprint& fingerprint) {
  std::string material = "ft-confirmation-v1\nflash\n";
  material += serial;
  material.push_back('\n');
  material += partition;
  material.push_back('\n');
  material += std::to_string(fingerprint.size);
  material.push_back('\n');
  material += fingerprint.sha256;
  material.push_back('\n');
  return core::sha256_hex(material);
}

std::string erase_confirmation_token(std::string_view serial, std::string_view partition) {
  std::string material = "ft-confirmation-v1\nerase\n";
  material += serial;
  material.push_back('\n');
  material += partition;
  material.push_back('\n');
  return core::sha256_hex(material);
}

FlashService::FlashService(platform::Runner runner)
    : runner_(std::move(runner)), device_service_(runner_) {}

core::Result<PreparedOperation> FlashService::prepare_flash(
    const FlashRequest& request, const domain::ToolPaths& tools,
    const platform::ProcessOptions& observe_process) const {
  if (const auto invalid = validate_serial(request.serial)) {
    return *invalid;
  }

  domain::FastbootCommandBuilder validation_builder(tools.fastboot);
  auto validation = validation_builder.flash(request.partition, request.image);
  if (!validation.ok()) {
    return validation.error();
  }
  auto fingerprint = core::fingerprint_file(request.image);
  if (!fingerprint.ok()) {
    return fingerprint.error();
  }

  auto selected = device_service_.select_fastboot(request.serial, tools, observe_process);
  if (!selected.ok()) {
    return selected.error();
  }

  domain::FastbootCommandBuilder builder(tools.fastboot);
  builder.serial(selected.value().serial);
  auto command = builder.flash(request.partition, request.image);
  if (!command.ok()) {
    return command.error();
  }

  PreparedOperation prepared;
  prepared.device = selected.value();
  prepared.command = std::move(command.value());
  prepared.image_fingerprint = std::move(fingerprint.value());
  return prepared;
}

core::Result<PreparedOperation> FlashService::prepare_erase(
    const EraseRequest& request, const domain::ToolPaths& tools,
    const platform::ProcessOptions& observe_process) const {
  if (const auto invalid = validate_serial(request.serial)) {
    return *invalid;
  }

  domain::FastbootCommandBuilder validation_builder(tools.fastboot);
  auto validation = validation_builder.erase(request.partition);
  if (!validation.ok()) {
    return validation.error();
  }

  auto selected = device_service_.select_fastboot(request.serial, tools, observe_process);
  if (!selected.ok()) {
    return selected.error();
  }

  domain::FastbootCommandBuilder builder(tools.fastboot);
  builder.serial(selected.value().serial);
  auto command = builder.erase(request.partition);
  if (!command.ok()) {
    return command.error();
  }

  PreparedOperation prepared;
  prepared.device = selected.value();
  prepared.command = std::move(command.value());
  return prepared;
}

core::Result<void> FlashService::flash(const FlashRequest& request,
                                       const domain::ToolPaths& tools,
                                       const OperationProcessOptions& processes) const {
  if (!request.confirmed || request.confirmation_token.empty()) {
    return unconfirmed_error("flash", request.serial, request.partition, request.image);
  }

  auto prepared = prepare_flash(request, tools, processes.observe);
  if (!prepared.ok()) {
    return prepared.error();
  }
  if (!prepared.value().image_fingerprint) {
    return core::Error{core::ErrorCode::Internal, "flash preparation produced no image fingerprint",
                       "this is an internal error; report it with the command you ran"};
  }
  const std::string expected =
      flash_confirmation_token(prepared.value().device.serial, request.partition,
                               *prepared.value().image_fingerprint);
  if (request.confirmation_token != expected) {
    return token_mismatch_error("flash", prepared.value().device.serial, request.partition,
                                request.image);
  }

  auto run = run_tool(runner_, prepared.value().command.argv, processes.execute, "fastboot",
                      "--fastboot-path");
  if (!run.ok()) {
    return run.error();
  }
  return {};
}

core::Result<void> FlashService::erase(const EraseRequest& request,
                                       const domain::ToolPaths& tools,
                                       const OperationProcessOptions& processes) const {
  if (!request.confirmed || request.confirmation_token.empty()) {
    return unconfirmed_error("erase", request.serial, request.partition, {});
  }

  auto prepared = prepare_erase(request, tools, processes.observe);
  if (!prepared.ok()) {
    return prepared.error();
  }
  const std::string expected =
      erase_confirmation_token(prepared.value().device.serial, request.partition);
  if (request.confirmation_token != expected) {
    return token_mismatch_error("erase", prepared.value().device.serial, request.partition, {});
  }

  auto run = run_tool(runner_, prepared.value().command.argv, processes.execute, "fastboot",
                      "--fastboot-path");
  if (!run.ok()) {
    return run.error();
  }
  return {};
}

}  // namespace ft::services
