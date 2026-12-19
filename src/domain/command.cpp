#include "domain/command.h"

#include <optional>
#include <system_error>
#include <utility>

#include "core/error.h"
#include "core/text.h"

namespace ft::domain {
namespace {

std::optional<core::Error> validate_token(std::string_view value, std::string_view name) {
  if (value.empty()) {
    return core::Error{core::ErrorCode::Usage, std::string(name) + " must not be empty",
                       "check the argument value"};
  }
  if (value.front() == '-') {
    return core::Error{core::ErrorCode::Usage,
                       std::string(name) + " must not start with '-': '" + std::string(value) +
                           "'",
                       "check the argument value"};
  }
  for (char c : value) {
    if (core::is_ascii_space(c)) {
      return core::Error{core::ErrorCode::Usage,
                         std::string(name) + " must not contain whitespace: '" +
                             std::string(value) + "'",
                         "check the argument value"};
    }
  }
  return std::nullopt;
}

std::string flash_risk_note(std::string_view partition, std::string_view image) {
  return "writes image '" + std::string(image) + "' to partition '" + std::string(partition) +
         "'; this overwrites the partition and can brick the device if the image is wrong";
}

std::string erase_risk_note(std::string_view partition) {
  return "erases partition '" + std::string(partition) +
         "'; this destroys its contents and can brick the device";
}

}  // namespace

AdbCommandBuilder::AdbCommandBuilder(std::string tool) : tool_(std::move(tool)) {}

AdbCommandBuilder& AdbCommandBuilder::serial(std::string serial) {
  if (serial.empty()) {
    serial_.reset();
  } else {
    serial_ = std::move(serial);
  }
  return *this;
}

std::vector<std::string> AdbCommandBuilder::base() const {
  std::vector<std::string> argv;
  argv.push_back(tool_);
  if (serial_.has_value()) {
    argv.emplace_back("-s");
    argv.push_back(*serial_);
  }
  return argv;
}

Command AdbCommandBuilder::devices_l() const {
  Command command;
  command.argv = base();
  command.argv.emplace_back("devices");
  command.argv.emplace_back("-l");
  return command;
}

Command AdbCommandBuilder::reboot(std::string_view target) const {
  Command command;
  command.argv = base();
  command.argv.emplace_back("reboot");
  if (!target.empty()) {
    command.argv.emplace_back(target);
  }
  return command;
}

Command AdbCommandBuilder::shell(std::vector<std::string> args) const {
  Command command;
  command.argv = base();
  command.argv.emplace_back("shell");
  for (auto& arg : args) {
    command.argv.push_back(std::move(arg));
  }
  return command;
}

FastbootCommandBuilder::FastbootCommandBuilder(std::string tool) : tool_(std::move(tool)) {}

FastbootCommandBuilder& FastbootCommandBuilder::serial(std::string serial) {
  if (serial.empty()) {
    serial_.reset();
  } else {
    serial_ = std::move(serial);
  }
  return *this;
}

std::vector<std::string> FastbootCommandBuilder::base() const {
  std::vector<std::string> argv;
  argv.push_back(tool_);
  if (serial_.has_value()) {
    argv.emplace_back("-s");
    argv.push_back(*serial_);
  }
  return argv;
}

Command FastbootCommandBuilder::devices_l() const {
  Command command;
  command.argv = base();
  command.argv.emplace_back("devices");
  command.argv.emplace_back("-l");
  return command;
}

Command FastbootCommandBuilder::reboot(std::string_view mode) const {
  Command command;
  command.argv = base();
  command.argv.emplace_back("reboot");
  if (!mode.empty()) {
    command.argv.emplace_back(mode);
  }
  return command;
}

core::Result<Command> FastbootCommandBuilder::getvar(std::string_view variable) const {
  if (const auto invalid = validate_token(variable, "getvar variable")) {
    return *invalid;
  }
  Command command;
  command.argv = base();
  command.argv.emplace_back("getvar");
  command.argv.emplace_back(variable);
  return command;
}

core::Result<Command> FastbootCommandBuilder::fetch(
    std::string_view partition, const std::filesystem::path& image) const {
  if (const auto invalid = validate_token(partition, "partition name")) {
    return *invalid;
  }
  if (image.empty()) {
    return core::Error{core::ErrorCode::Usage, "fetch output path must not be empty",
                       "provide a local output file"};
  }
  Command command;
  command.argv = base();
  command.argv.emplace_back("fetch");
  command.argv.emplace_back(partition);
  command.argv.push_back(image.string());
  return command;
}

core::Result<Command> FastbootCommandBuilder::flash(std::string_view partition,
                                                    const std::filesystem::path& image) const {
  if (const auto invalid = validate_token(partition, "partition name")) {
    return *invalid;
  }

  std::error_code ec;
  const auto status = std::filesystem::status(image, ec);
  if (ec || !std::filesystem::exists(status) || !std::filesystem::is_regular_file(status)) {
    std::string message =
        "image file '" + image.string() + "' does not exist or is not a regular file";
    std::vector<std::string> context;
    if (ec) {
      context.emplace_back("filesystem: " + ec.message());
    }
    return core::Error{core::ErrorCode::IoError, std::move(message),
                       "check that the image path exists and is readable", std::move(context)};
  }

  Command command;
  command.argv = base();
  command.argv.emplace_back("flash");
  command.argv.emplace_back(partition);
  command.argv.push_back(image.string());
  command.risk_note = flash_risk_note(partition, image.string());
  return command;
}

core::Result<Command> FastbootCommandBuilder::erase(std::string_view partition) const {
  if (const auto invalid = validate_token(partition, "partition name")) {
    return *invalid;
  }
  Command command;
  command.argv = base();
  command.argv.emplace_back("erase");
  command.argv.emplace_back(partition);
  command.risk_note = erase_risk_note(partition);
  return command;
}

}  // namespace ft::domain
