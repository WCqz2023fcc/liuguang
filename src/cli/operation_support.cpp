#include "cli/operation_support.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "cli/output.h"
#include "core/text.h"

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace ft::cli {

bool stdin_is_tty() {
#if defined(_WIN32)
  return _isatty(_fileno(stdin)) != 0;
#else
  return ::isatty(STDIN_FILENO) != 0;
#endif
}

std::string sanitize_display(std::string_view value) {
  return platform::sanitize_output(std::string(value));
}

platform::ProcessOptions observation_process() {
  platform::ProcessOptions options;
  options.timeout = std::chrono::seconds(10);
  return options;
}

platform::ProcessOptions execution_process() {
  // Never kill an in-progress flash/erase because of a short default timeout.
  platform::ProcessOptions options;
  options.timeout = std::chrono::milliseconds::zero();
  return options;
}

services::OperationProcessOptions operation_processes() {
  return services::OperationProcessOptions{observation_process(), execution_process()};
}

void print_operation_risk(const std::string& target, const std::string& risk_note,
                          const std::optional<core::FileFingerprint>& fingerprint,
                          const std::vector<std::string>& extra_context) {
  for (const auto& item : extra_context) {
    std::cerr << "ft: " << sanitize_display(item) << '\n';
  }
  std::cerr << "ft: target device: " << sanitize_display(target) << '\n';
  std::cerr << "ft: risk: " << sanitize_display(risk_note) << '\n';
  if (fingerprint.has_value()) {
    std::cerr << "ft: image size: " << fingerprint->size << " bytes\n";
    std::cerr << "ft: image sha256: " << sanitize_display(fingerprint->sha256) << '\n';
  }
}

void print_risk(const services::PreparedOperation& prepared, bool flash) {
  print_operation_risk(prepared.device.serial, prepared.command.risk_note,
                       flash ? prepared.image_fingerprint : std::nullopt);
}

bool confirm_interactively() {
  std::cerr << "ft: type 'yes' to confirm: " << std::flush;
  std::string answer;
  if (!std::getline(std::cin, answer)) {
    return false;
  }
  return core::trim_ascii(answer) == "yes";
}

int safety_refused(bool json, std::string_view operation, const std::string& target,
                   const std::string& partition, const std::string& image,
                   const std::string& risk_note,
                   const std::optional<core::FileFingerprint>& fingerprint,
                   std::vector<std::string> extra_context) {
  std::vector<std::string> context;
  context.emplace_back("target device: " + target);
  if (!partition.empty()) {
    context.emplace_back("partition: " + partition);
  }
  if (!image.empty()) {
    context.emplace_back("image: " + image);
  }
  context.emplace_back("risk: " + risk_note);
  if (fingerprint.has_value()) {
    context.emplace_back("image sha256: " + fingerprint->sha256 + " (" +
                         std::to_string(fingerprint->size) + " bytes)");
  }
  context.insert(context.end(), std::make_move_iterator(extra_context.begin()),
                 std::make_move_iterator(extra_context.end()));
  const core::Error error{core::ErrorCode::SafetyRefused,
                          std::string(operation) + " was not confirmed",
                          "review the risk note and pass --yes-i-know (or confirm interactively)",
                          std::move(context)};
  print_error(error, json);
  return core::exit_code_value(error.code);
}

}  // namespace ft::cli
