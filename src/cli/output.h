#pragma once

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

void print_error(const core::Error& error, bool json);
void print_version(bool json);
void print_dry_run(const std::vector<domain::Command>& commands, bool json);
void print_devices(const std::vector<domain::Device>& devices,
                   const std::vector<std::string>& warnings, bool json);
void print_wait_result(const services::WaitResult& result, bool json,
                       const core::Error* error = nullptr);
void print_getvar_result(const services::GetvarResult& result, bool json);

}  // namespace ft::cli
