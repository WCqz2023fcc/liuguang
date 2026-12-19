#include <CLI/CLI.hpp>

#include <chrono>
#include <exception>
#include <iostream>
#include <optional>
#include <string>

#include "cli/devices_command.h"
#include "cli/output.h"
#include "cli/wait_command.h"
#include "core/version.h"

int main(int argc, char** argv) {
  CLI::App app{"ft - Android flashing tool"};

  bool version_flag = false;
  app.add_flag("--version", version_flag, "Print version and exit");

  std::string adb_path = "adb";
  std::string fastboot_path = "fastboot";
  std::string serial;
  bool json = false;
  bool dry_run = false;
  app.add_option("--adb-path", adb_path, "Path to the adb executable [default: adb]");
  app.add_option("--fastboot-path", fastboot_path,
                 "Path to the fastboot executable [default: fastboot]");
  CLI::Option* serial_option =
      app.add_option("--serial", serial,
                     "Target device serial; required when more than one device is detected");
  app.add_flag("--json", json, "Write machine-readable JSON to stdout");
  app.add_flag("--dry-run", dry_run, "Print the commands that would run without executing them");

  constexpr const char* kGlobalFooter =
      "Global options may appear before or after the subcommand: --adb-path, --fastboot-path, "
      "--serial, --json, --dry-run.";

  auto* devices_cmd = app.add_subcommand("devices", "List devices visible to adb and fastboot");
  // Let global options appear after the subcommand as well as before it.
  devices_cmd->fallthrough(true);
  devices_cmd->footer(kGlobalFooter);
  auto* version_cmd = app.add_subcommand("version", "Print version and exit");
  version_cmd->fallthrough(true);
  version_cmd->footer(kGlobalFooter);

  std::string wait_target;
  long long wait_timeout_ms = 60000;
  long long wait_poll_interval_ms = 500;
  auto* wait_cmd = app.add_subcommand("wait", "Wait for a device to reach a state");
  wait_cmd->fallthrough(true);
  wait_cmd->footer(kGlobalFooter);
  wait_cmd->add_option(
      "state", wait_target,
      "Target state: device, fastboot (alias bootloader), recovery, sideload, offline, "
      "unauthorized, authorizing, host")->required();
  wait_cmd->add_option(
      "--timeout-ms", wait_timeout_ms,
      "Wait-loop timeout in milliseconds after device selection; 0 waits forever [default: 60000]");
  wait_cmd->add_option("--poll-interval-ms", wait_poll_interval_ms,
                       "Poll interval in milliseconds, at least 100 [default: 500]");

  if (argc == 1) {
    std::cout << app.help();
    return 2;
  }

  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& e) {
    const int rc = app.exit(e);
    return rc == 0 ? 0 : 2;
  } catch (const std::exception& error) {
    ft::cli::print_error(ft::core::Error{ft::core::ExitCode::Internal,
                                         "unexpected internal error", error.what()});
    return ft::core::exit_code_value(ft::core::ExitCode::Internal);
  }

  try {
    if (version_flag || version_cmd->parsed()) {
      std::cout << "ft " << ft::core::version() << '\n';
      return 0;
    }

    const std::optional<std::string> selected_serial =
        serial_option->count() > 0 ? std::optional<std::string>(serial) : std::nullopt;

    if (devices_cmd->parsed()) {
      ft::cli::DevicesOptions options;
      options.tools.adb = adb_path;
      options.tools.fastboot = fastboot_path;
      options.serial = selected_serial;
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_devices(options);
    }

    if (wait_cmd->parsed()) {
      ft::cli::WaitCommandOptions options;
      options.tools.adb = adb_path;
      options.tools.fastboot = fastboot_path;
      options.serial = selected_serial;
      options.target = wait_target;
      options.timeout = std::chrono::milliseconds{wait_timeout_ms};
      options.poll_interval = std::chrono::milliseconds{wait_poll_interval_ms};
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_wait(options);
    }

    std::cout << app.help();
    return 2;
  } catch (const std::exception& error) {
    ft::cli::print_error(ft::core::Error{ft::core::ExitCode::Internal,
                                         "unexpected internal error", error.what()});
    return ft::core::exit_code_value(ft::core::ExitCode::Internal);
  }
}
