#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct GetvarOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string variable;
  bool json = false;
  bool dry_run = false;
  std::chrono::milliseconds timeout{10000};
};

int run_getvar(const GetvarOptions& options);

}  // namespace ft::cli
