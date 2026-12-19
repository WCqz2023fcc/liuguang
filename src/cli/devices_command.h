#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct DevicesOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  bool json = false;
  bool dry_run = false;
  std::chrono::milliseconds timeout{10000};
};

int run_devices(const DevicesOptions& options);

}  // namespace ft::cli
