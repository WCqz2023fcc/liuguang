#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "core/error.h"
#include "core/result.h"
#include "domain/command.h"

namespace ft::domain {

enum class RebootTarget {
  System,
  Recovery,
  Bootloader,
  Fastbootd,
  Edl,
};

// The transport currently carrying the selected device. The reboot command is
// built with the command family of that mode, not from the target alone.
enum class RebootMode {
  Adb,
  Fastboot,
};

// Canonical tokens: system, recovery, bootloader, fastbootd, edl.
std::string_view to_string(RebootTarget target);
std::optional<RebootTarget> reboot_target_from_token(std::string_view token);
std::string_view to_string(RebootMode mode);

// Risk text shared by CLI and GUI confirmations. The note is target-specific
// but intentionally does not depend on the selected serial.
std::string reboot_risk_note(RebootTarget target);

// EDL (9008) entry commands differ by device model and SoC; the tool never
// invents one. The returned error is a Usage error and starts no process.
core::Error edl_reboot_unsupported_error();

// Builds the reboot command using the selected device's current transport.
// `system` from fastboot is a plain `fastboot reboot`, while `fastbootd` from
// ADB is `adb reboot fastboot`. An empty serial means no `-s` option. EDL
// returns edl_reboot_unsupported_error(). The caller is responsible for
// validating a non-empty serial.
core::Result<Command> build_reboot_command(RebootTarget target, RebootMode mode,
                                           const ToolPaths& tools,
                                           std::string_view serial);

}  // namespace ft::domain
