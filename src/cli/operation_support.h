#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
#include "platform/process.h"
#include "services/flash_service.h"
#include "services/operation_process.h"

namespace ft::cli {

bool stdin_is_tty();
std::string sanitize_display(std::string_view value);
platform::ProcessOptions observation_process();
platform::ProcessOptions execution_process();
services::OperationProcessOptions operation_processes();
void print_operation_risk(const std::string& target, const std::string& risk_note,
                          const std::optional<core::FileFingerprint>& fingerprint,
                          const std::vector<std::string>& extra_context = {});
void print_risk(const services::PreparedOperation& prepared, bool flash);
bool confirm_interactively();
int safety_refused(bool json, std::string_view operation, const std::string& target,
                   const std::string& partition, const std::string& image,
                   const std::string& risk_note,
                   const std::optional<core::FileFingerprint>& fingerprint,
                   std::vector<std::string> extra_context = {});

}  // namespace ft::cli
