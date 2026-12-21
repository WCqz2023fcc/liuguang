#include <CLI/CLI.hpp>

#include <chrono>
#include <exception>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "cli/backup_command.h"
#include "cli/devices_command.h"
#include "cli/flash_command.h"
#include "cli/getvar_command.h"
#include "cli/output.h"
#include "cli/reboot_command.h"
#include "cli/restore_command.h"
#include "cli/wait_command.h"
#include "core/error.h"
#include "domain/command.h"
#include "domain/device.h"
#include "services/tool_locator.h"

namespace {

bool json_requested(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--json") {
      return true;
    }
    if (arg.rfind("--json=", 0) == 0) {
      const std::string_view value = arg.substr(7);
      if (value != "false" && value != "0") {
        return true;
      }
    }
  }
  return false;
}

int usage_error(bool json, std::string message, std::string hint) {
  const ft::core::Error error{ft::core::ErrorCode::Usage, std::move(message), std::move(hint)};
  ft::cli::print_error(error, json);
  return ft::core::exit_code_value(error.code);
}

}  // namespace

int main(int argc, char** argv) {
  CLI::App app{"ft - Android flashing tool"};

  bool version_flag = false;
  app.add_flag("--version", version_flag, "Print version and exit");

  std::string adb_path;
  std::string fastboot_path;
  std::string serial;
  bool json = false;
  bool dry_run = false;
  CLI::Option* adb_path_option = app.add_option(
      "--adb-path", adb_path,
      "Path to the adb executable; overrides project-local, FT_PLATFORM_TOOLS_DIR and PATH lookup");
  CLI::Option* fastboot_path_option = app.add_option(
      "--fastboot-path", fastboot_path,
      "Path to the fastboot executable; overrides project-local, FT_PLATFORM_TOOLS_DIR and PATH lookup");
  CLI::Option* serial_option =
      app.add_option("-s,--serial", serial,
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
  std::string wait_state_option;
  long long wait_timeout_ms = 60000;
  long long wait_timeout_with_unit_ms = 0;
  long long wait_poll_interval_ms = 500;
  auto* wait_cmd = app.add_subcommand("wait", "Wait for a device to reach a state");
  wait_cmd->fallthrough(true);
  wait_cmd->footer(kGlobalFooter);
  wait_cmd->add_option(
      "target", wait_target,
      "Target state: device, fastboot (alias bootloader), recovery, sideload, offline, "
      "unauthorized, authorizing, host");
  wait_cmd->add_option("--state", wait_state_option,
                       "Target state (alternative to the positional argument)");
  auto* wait_timeout_ms_option = wait_cmd->add_option(
      "--timeout-ms", wait_timeout_ms,
      "Wait-loop timeout in milliseconds after device selection; 0 waits forever [default: 60000]");
  std::map<std::string, long long> timeout_units{
      {"ms", 1}, {"s", 1000}, {"m", 60000}, {"h", 3600000}};
  auto* wait_timeout_option =
      wait_cmd
          ->add_option("--timeout", wait_timeout_with_unit_ms,
                       "Wait-loop timeout with unit, e.g. 60s or 500ms (alternative to --timeout-ms)")
          ->transform(CLI::AsNumberWithUnit(
              std::move(timeout_units),
              CLI::AsNumberWithUnit::CASE_INSENSITIVE | CLI::AsNumberWithUnit::UNIT_REQUIRED))
          ->type_name("DURATION");
  wait_cmd->add_option("--poll-interval-ms", wait_poll_interval_ms,
                       "Poll interval in milliseconds, at least 100 [default: 500]");

  std::string getvar_variable;
  auto* getvar_cmd = app.add_subcommand("getvar", "Read a variable from a fastboot device");
  getvar_cmd->fallthrough(true);
  getvar_cmd->footer(kGlobalFooter);
  getvar_cmd->add_option("variable", getvar_variable, "Variable name, or 'all'")->required();

  std::string flash_partition;
  std::string flash_image;
  bool flash_yes_i_know = false;
  auto* flash_cmd = app.add_subcommand("flash", "Flash an image to a fastboot partition");
  flash_cmd->fallthrough(true);
  flash_cmd->footer(kGlobalFooter);
  flash_cmd->add_option("partition", flash_partition, "Target partition")->required();
  flash_cmd->add_option("image", flash_image, "Image file")->required();
  flash_cmd->add_flag("--yes-i-know", flash_yes_i_know,
                      "Confirm the risk note and allow the write operation");

  std::string erase_partition;
  bool erase_yes_i_know = false;
  auto* erase_cmd = app.add_subcommand("erase", "Erase a fastboot partition");
  erase_cmd->fallthrough(true);
  erase_cmd->footer(kGlobalFooter);
  erase_cmd->add_option("partition", erase_partition, "Target partition")->required();
  erase_cmd->add_flag("--yes-i-know", erase_yes_i_know,
                      "Confirm the risk note and allow the write operation");

  std::string reboot_target;
  bool reboot_yes_i_know = false;
  auto* reboot_cmd =
      app.add_subcommand("reboot", "Reboot a device to system, recovery, bootloader or fastbootd");
  reboot_cmd->fallthrough(true);
  reboot_cmd->footer(kGlobalFooter);
  reboot_cmd->add_option("target", reboot_target,
                         "Target: system, recovery, bootloader or fastbootd; edl is not supported")
      ->required();
  reboot_cmd->add_flag("--yes-i-know", reboot_yes_i_know,
                       "Confirm the risk note and allow the reboot");

  std::string backup_partition;
  std::string backup_output;
  auto* backup_cmd = app.add_subcommand("backup", "Back up a fastboot partition to a local image");
  backup_cmd->fallthrough(true);
  backup_cmd->footer(kGlobalFooter);
  backup_cmd->add_option("partition", backup_partition, "Partition to fetch")->required();
  backup_cmd->add_option("output", backup_output, "Local output image path")->required();

  std::string verify_image;
  auto* verify_cmd = app.add_subcommand("verify", "Verify a local ft backup image");
  verify_cmd->fallthrough(true);
  verify_cmd->footer(kGlobalFooter);
  verify_cmd->add_option("image", verify_image, "Backup image path")->required();

  std::string restore_image;
  bool restore_yes_i_know = false;
  auto* restore_cmd = app.add_subcommand("restore", "Restore a verified ft backup image");
  restore_cmd->fallthrough(true);
  restore_cmd->footer(kGlobalFooter);
  restore_cmd->add_option("image", restore_image, "Backup image path")->required();
  restore_cmd->add_flag("--yes-i-know", restore_yes_i_know,
                        "Confirm the risk note and allow the write operation");

  if (argc == 1) {
    std::cout << app.help();
    return 2;
  }

  const bool early_json = json_requested(argc, argv);

  try {
    app.parse(argc, argv);
  } catch (const CLI::Success& e) {
    const int rc = app.exit(e);
    return rc == 0 ? 0 : 2;
  } catch (const CLI::ParseError& e) {
    if (early_json) {
      ft::cli::print_error(
          ft::core::Error{ft::core::ErrorCode::Usage, std::string("invalid command line: ") + e.what(),
                          "run 'ft --help' for usage", {"cli: " + e.get_name()}},
          true);
      return ft::core::exit_code_value(ft::core::ErrorCode::Usage);
    }
    const int rc = app.exit(e);
    return rc == 0 ? 0 : 2;
  } catch (const std::exception& error) {
    ft::cli::print_error(
        ft::core::Error{ft::core::ErrorCode::Internal, "unexpected internal error",
                        "this is an internal error; report it with the command you ran",
                        {std::string("exception: ") + error.what()}},
        early_json);
    return ft::core::exit_code_value(ft::core::ErrorCode::Internal);
  }

  try {
    if (version_flag || version_cmd->parsed()) {
      ft::cli::print_version(json);
      return 0;
    }

    const ft::services::ToolLocator tool_locator = ft::services::ToolLocator::for_host();
    const std::optional<std::string> adb_path_override =
        adb_path_option->count() > 0 ? std::optional<std::string>(adb_path) : std::nullopt;
    const std::optional<std::string> fastboot_path_override =
        fastboot_path_option->count() > 0 ? std::optional<std::string>(fastboot_path)
                                          : std::nullopt;
    ft::domain::ToolPaths tools;
    tools.adb = tool_locator.resolve("adb", adb_path_override);
    tools.fastboot = tool_locator.resolve("fastboot", fastboot_path_override);

    const std::optional<std::string> selected_serial =
        serial_option->count() > 0 ? std::optional<std::string>(serial) : std::nullopt;
    if (selected_serial && !ft::domain::is_valid_serial(*selected_serial)) {
      return usage_error(json, "invalid --serial '" + *selected_serial + "'",
                         "use visible ASCII without whitespace");
    }

    if (devices_cmd->parsed()) {
      ft::cli::DevicesOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_devices(options);
    }

    if (wait_cmd->parsed()) {
      std::string target = wait_target;
      if (!wait_state_option.empty()) {
        if (!target.empty() && target != wait_state_option) {
          return usage_error(
              json, "conflicting wait target states",
              "provide the state positionally or with --state, not two different values");
        }
        target = wait_state_option;
      }
      if (target.empty()) {
        return usage_error(json, "missing wait target state",
                           "provide a state, for example 'ft wait fastboot'");
      }
      if (wait_timeout_ms_option->count() > 0 && wait_timeout_option->count() > 0) {
        return usage_error(json, "conflicting timeout options",
                           "use either --timeout-ms or --timeout, not both");
      }
      const long long timeout_ms =
          wait_timeout_option->count() > 0 ? wait_timeout_with_unit_ms : wait_timeout_ms;

      ft::cli::WaitCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.target = target;
      options.timeout = std::chrono::milliseconds{timeout_ms};
      options.poll_interval = std::chrono::milliseconds{wait_poll_interval_ms};
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_wait(options);
    }

    if (getvar_cmd->parsed()) {
      ft::cli::GetvarOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.variable = getvar_variable;
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_getvar(options);
    }

    if (flash_cmd->parsed()) {
      ft::cli::FlashCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.partition = flash_partition;
      options.image = flash_image;
      options.json = json;
      options.dry_run = dry_run;
      options.yes_i_know = flash_yes_i_know;
      return ft::cli::run_flash(options);
    }

    if (erase_cmd->parsed()) {
      ft::cli::EraseCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.partition = erase_partition;
      options.json = json;
      options.dry_run = dry_run;
      options.yes_i_know = erase_yes_i_know;
      return ft::cli::run_erase(options);
    }

    if (reboot_cmd->parsed()) {
      ft::cli::RebootCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.target = reboot_target;
      options.json = json;
      options.dry_run = dry_run;
      options.yes_i_know = reboot_yes_i_know;
      return ft::cli::run_reboot(options);
    }

    if (backup_cmd->parsed()) {
      ft::cli::BackupCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.partition = backup_partition;
      options.output = backup_output;
      options.json = json;
      options.dry_run = dry_run;
      return ft::cli::run_backup(options);
    }

    if (verify_cmd->parsed()) {
      ft::cli::VerifyCommandOptions options;
      options.image = verify_image;
      options.json = json;
      return ft::cli::run_verify(options);
    }

    if (restore_cmd->parsed()) {
      ft::cli::RestoreCommandOptions options;
      options.tools = tools;
      options.serial = selected_serial;
      options.image = restore_image;
      options.json = json;
      options.dry_run = dry_run;
      options.yes_i_know = restore_yes_i_know;
      return ft::cli::run_restore(options);
    }

    if (json) {
      return usage_error(json, "no subcommand specified", "run 'ft --help' for usage");
    }
    std::cout << app.help();
    return 2;
  } catch (const std::exception& error) {
    const ft::core::Error internal{ft::core::ErrorCode::Internal, "unexpected internal error",
                                   "this is an internal error; report it with the command you ran",
                                   {std::string("exception: ") + error.what()}};
    ft::cli::print_error(internal, json);
    return ft::core::exit_code_value(internal.code);
  }
}
