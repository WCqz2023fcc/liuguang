#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "domain/command.h"

namespace ft::cli {

struct BackupCommandOptions {
  domain::ToolPaths tools;
  std::optional<std::string> serial;
  std::string partition;
  std::filesystem::path output;
  bool json = false;
  bool dry_run = false;
};

struct VerifyCommandOptions {
  std::filesystem::path image;
  bool json = false;
};

int run_backup(const BackupCommandOptions& options);
int run_verify(const VerifyCommandOptions& options);

}  // namespace ft::cli
