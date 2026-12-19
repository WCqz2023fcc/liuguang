#include <CLI/CLI.hpp>

#include <iostream>
#include <string>

#include "cli/devices_command.h"
#include "core/version.h"

int main(int argc, char** argv) {
  CLI::App app{"ft - Android flashing tool"};

  bool version_flag = false;
  app.add_flag("--version", version_flag, "Print version and exit");

  std::string adb_path = "adb";
  std::string fastboot_path = "fastboot";
  bool json = false;
  bool dry_run = false;
  app.add_option("--adb-path", adb_path, "Path to the adb executable [default: adb]");
  app.add_option("--fastboot-path", fastboot_path,
                 "Path to the fastboot executable [default: fastboot]");
  app.add_flag("--json", json, "Write machine-readable JSON to stdout");
  app.add_flag("--dry-run", dry_run, "Print the commands that would run without executing them");

  constexpr const char* kGlobalFooter =
      "Global options may appear before or after the subcommand: --adb-path, --fastboot-path, "
      "--json, --dry-run.";

  auto* devices_cmd = app.add_subcommand("devices", "List devices visible to adb and fastboot");
  // Let global options appear after the subcommand as well as before it.
  devices_cmd->fallthrough(true);
  devices_cmd->footer(kGlobalFooter);
  auto* version_cmd = app.add_subcommand("version", "Print version and exit");
  version_cmd->fallthrough(true);
  version_cmd->footer(kGlobalFooter);

  if (argc == 1) {
    std::cout << app.help();
    return 2;
  }

  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& e) {
    const int rc = app.exit(e);
    return rc == 0 ? 0 : 2;
  }

  if (version_flag || version_cmd->parsed()) {
    std::cout << "ft " << ft::core::version() << '\n';
    return 0;
  }

  if (devices_cmd->parsed()) {
    ft::cli::DevicesOptions options;
    options.tools.adb = adb_path;
    options.tools.fastboot = fastboot_path;
    options.json = json;
    options.dry_run = dry_run;
    return ft::cli::run_devices(options);
  }

  std::cout << app.help();
  return 2;
}
