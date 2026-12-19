#include "cli/devices_command.h"

#include <vector>

#include "cli/output.h"
#include "core/error.h"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::cli {

int run_devices(const DevicesOptions& options) {
  if (options.serial.has_value() && options.serial->empty()) {
    print_error(core::Error{core::ExitCode::Usage, "--serial must not be empty", ""});
    return core::exit_code_value(core::ExitCode::Usage);
  }

  domain::AdbCommandBuilder adb(options.tools.adb);
  domain::FastbootCommandBuilder fastboot(options.tools.fastboot);
  const domain::Command adb_command = adb.devices_l();
  const domain::Command fastboot_command = fastboot.devices_l();

  if (options.dry_run) {
    print_dry_run({adb_command, fastboot_command}, options.json);
    return 0;
  }

  platform::ProcessOptions process_options;
  process_options.timeout = options.timeout;

  services::DeviceService service;
  if (!options.serial) {
    auto result = service.enumerate(options.tools, process_options);
    if (!result.ok()) {
      print_error(result.error());
      return core::exit_code_value(result.error().code);
    }
    print_devices(result.value().devices, result.value().warnings, options.json);
    return 0;
  }

  auto listed = service.list(options.tools, process_options);
  if (!listed.ok()) {
    print_error(listed.error());
    return core::exit_code_value(listed.error().code);
  }

  auto selected = domain::select_device(listed.value().devices, options.serial);
  if (!selected.ok()) {
    print_error(selected.error());
    return core::exit_code_value(selected.error().code);
  }

  print_devices(selected.value().observations, listed.value().warnings, options.json);
  return 0;
}

}  // namespace ft::cli
