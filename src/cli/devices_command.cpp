#include "cli/devices_command.h"

#include "cli/output.h"
#include "core/error.h"
#include "platform/process.h"
#include "services/device_enumerator.h"

namespace ft::cli {

int run_devices(const DevicesOptions& options) {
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

  services::DeviceEnumerator enumerator;
  auto result = enumerator.enumerate(options.tools, process_options);
  if (!result.ok()) {
    print_error(result.error());
    return core::exit_code_value(result.error().code);
  }

  print_devices(result.value().devices, result.value().warnings, options.json);
  return 0;
}

}  // namespace ft::cli
