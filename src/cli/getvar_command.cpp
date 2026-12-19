#include "cli/getvar_command.h"

#include <chrono>

#include "cli/output.h"
#include "core/error.h"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::cli {

int run_getvar(const GetvarOptions& options) {
  if (options.serial.has_value() && options.serial->empty()) {
    print_error(core::Error{core::ErrorCode::Usage, "--serial must not be empty",
                            "provide a valid device serial"},
                options.json);
    return core::exit_code_value(core::ErrorCode::Usage);
  }

  domain::FastbootCommandBuilder builder(options.tools.fastboot);
  if (options.dry_run) {
    if (options.serial) {
      builder.serial(*options.serial);
    }
    auto command = builder.getvar(options.variable);
    if (!command.ok()) {
      print_error(command.error(), options.json);
      return core::exit_code_value(command.error().code);
    }
    print_dry_run({command.value()}, options.json);
    return 0;
  }

  platform::ProcessOptions process;
  process.timeout = options.timeout;

  services::DeviceService service;
  auto result = service.getvar(options.serial, options.variable, options.tools, process);
  if (!result.ok()) {
    print_error(result.error(), options.json);
    return core::exit_code_value(result.error().code);
  }
  print_getvar_result(result.value(), options.json);
  return 0;
}

}  // namespace ft::cli
