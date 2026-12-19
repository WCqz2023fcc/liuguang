#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct WaitCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string target;
  std::chrono::milliseconds timeout{60000};
  std::chrono::milliseconds poll_interval{500};
  bool json = false;
  bool dry_run = false;
};

int run_wait(const WaitCommandOptions& options);

}  // namespace ft::cli
