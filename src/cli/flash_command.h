#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct FlashCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string partition;
  std::filesystem::path image;
  bool json = false;
  bool dry_run = false;
  bool yes_i_know = false;
};

struct EraseCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string partition;
  bool json = false;
  bool dry_run = false;
  bool yes_i_know = false;
};

int run_flash(const FlashCommandOptions& options);
int run_erase(const EraseCommandOptions& options);

}  // namespace ft::cli
