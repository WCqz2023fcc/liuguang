#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct RestoreCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::filesystem::path image;
  bool json = false;
  bool dry_run = false;
  bool yes_i_know = false;
};

int run_restore(const RestoreCommandOptions& options);

}  // namespace ft::cli
