#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/error.h"
#include "domain/command.h"
#include "domain/device.h"

namespace ft::services {
struct GetvarResult;
struct WaitResult;
}

namespace ft::cli {

struct OperationOutput {
  std::string operation;
  std::string serial;
  std::string partition;
  std::string image;
  std::optional<std::uintmax_t> image_size;
  std::string image_sha256;
  std::string risk_note;
};

struct RebootOutput {
  std::string serial;
  std::string target;
  std::string risk_note;
};

struct BackupOutput {
  std::string serial;
  std::string partition;
  std::string image;
  std::string manifest;
  std::uintmax_t image_size = 0;
  std::string image_sha256;
};

struct VerifyOutput {
  std::string image;
  std::string manifest;
  std::string partition;
  std::string serial;
  std::uintmax_t image_size = 0;
  std::string image_sha256;
};

void print_error(const core::Error& error, bool json);
void print_version(bool json);
void print_dry_run(const std::vector<domain::Command>& commands, bool json);
void print_operation_result(const OperationOutput& result, bool json);
void print_reboot_result(const RebootOutput& result, bool json);
void print_backup_result(const BackupOutput& result, bool json);
void print_verify_result(const VerifyOutput& result, bool json);
void print_devices(const std::vector<domain::Device>& devices,
                   const std::vector<std::string>& warnings, bool json);
void print_wait_result(const services::WaitResult& result, bool json,
                       const core::Error* error = nullptr);
void print_getvar_result(const services::GetvarResult& result, bool json);

}  // namespace ft::cli
