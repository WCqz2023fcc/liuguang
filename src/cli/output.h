#pragma once

#include <string>
#include <vector>

#include "core/error.h"
#include "domain/command.h"
#include "domain/device.h"

namespace ft::services {
struct WaitResult;
}

namespace ft::cli {

// Quote argv for display in --dry-run output (POSIX shell quoting, regardless
// of the host platform; this is display only).
std::string format_argv(const std::vector<std::string>& argv);

void print_error(const core::Error& error);
void print_dry_run(const std::vector<domain::Command>& commands, bool json);
void print_devices(const std::vector<domain::Device>& devices,
                   const std::vector<std::string>& warnings, bool json);
void print_wait_result(const services::WaitResult& result, bool json);

}  // namespace ft::cli
