#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"

namespace ft::domain {

struct Command {
  std::vector<std::string> argv;
  // Non-empty for commands that write to the device. The CLI must display this
  // note before asking for confirmation (see docs/command-layer.md).
  std::string risk_note;

  [[nodiscard]] bool has_risk() const noexcept { return !risk_note.empty(); }
};

struct ToolPaths {
  std::string adb = "adb";
  std::string fastboot = "fastboot";
};

// Builds argv only; it never executes anything or touches the device.
class AdbCommandBuilder {
 public:
  explicit AdbCommandBuilder(std::string tool = "adb");

  // An empty serial clears the selection. A non-empty serial is emitted as
  // the global `-s <serial>` option, before the subcommand.
  AdbCommandBuilder& serial(std::string serial);

  [[nodiscard]] Command devices_l() const;
  [[nodiscard]] Command reboot(std::string_view target = {}) const;
  [[nodiscard]] Command shell(std::vector<std::string> args) const;

 private:
  [[nodiscard]] std::vector<std::string> base() const;

  std::string tool_;
  std::optional<std::string> serial_;
};

class FastbootCommandBuilder {
 public:
  explicit FastbootCommandBuilder(std::string tool = "fastboot");

  // An empty serial clears the selection. A non-empty serial is emitted as
  // the global `-s <serial>` option, before the subcommand.
  FastbootCommandBuilder& serial(std::string serial);

  [[nodiscard]] Command devices_l() const;
  // mode may be empty (plain reboot), "bootloader", "fastboot" or "recovery".
  [[nodiscard]] Command reboot(std::string_view mode = {}) const;
  [[nodiscard]] core::Result<Command> getvar(std::string_view variable) const;
  // Read-only partition fetch to a local file (used by backup).
  [[nodiscard]] core::Result<Command> fetch(std::string_view partition,
                                            const std::filesystem::path& image) const;

  // Validates that the image exists and is a regular file. The returned
  // command always carries a risk note.
  [[nodiscard]] core::Result<Command> flash(std::string_view partition,
                                            const std::filesystem::path& image) const;
  // The returned command always carries a risk note.
  [[nodiscard]] core::Result<Command> erase(std::string_view partition) const;

 private:
  [[nodiscard]] std::vector<std::string> base() const;

  std::string tool_;
  std::optional<std::string> serial_;
};

}  // namespace ft::domain
