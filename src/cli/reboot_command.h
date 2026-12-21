#pragma once

#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct RebootCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string target;
  bool json = false;
  bool dry_run = false;
  bool yes_i_know = false;
};

int run_reboot(const RebootCommandOptions& options);

}  // namespace ft::cli
