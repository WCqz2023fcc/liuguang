#include "domain/output_parser.h"

#include <cstddef>
#include <string>
#include <utility>

#include "core/error.h"
#include "core/text.h"

namespace ft::domain {
namespace {

core::Error parse_error(std::string message, std::string_view output) {
  std::vector<std::string> context;
  const std::string tail = core::tail_output(output);
  if (!tail.empty()) {
    context.emplace_back("output:\n" + tail);
  }
  return core::Error{core::ErrorCode::ParseError, std::move(message),
                     "check the tool output; the tool format may be unexpected",
                     std::move(context)};
}

bool starts_with(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

std::string abbreviate(std::string_view value) {
  constexpr std::size_t kMaxLength = 200;
  const auto prefix = core::truncate_utf8_prefix(value, kMaxLength);
  if (prefix.size() == value.size()) {
    return std::string(value);
  }
  std::string out(prefix);
  out += "...";
  return out;
}

std::string line_message(const char* source, std::size_t line_number, std::string_view message) {
  return std::string(source) + ": line " + std::to_string(line_number) + ": " +
         std::string(message);
}

// Extra columns on `devices -l` lines are key:value pairs. Tokens without a
// colon are reported as warnings instead of being dropped silently.
void parse_properties(const std::vector<std::string>& tokens, std::size_t start, Device& device,
                      const char* source, std::size_t line_number,
                      std::vector<std::string>& warnings) {
  for (std::size_t i = start; i < tokens.size(); ++i) {
    const std::string& token = tokens[i];
    const std::size_t colon = token.find(':');
    if (colon == std::string::npos || colon == 0) {
      warnings.push_back(line_message(source, line_number,
                                      "ignoring unexpected token '" + abbreviate(token) + "'"));
      continue;
    }
    device.properties.emplace(token.substr(0, colon), token.substr(colon + 1));
  }
}

std::size_t find_getvar_separator(std::string_view line) {
  for (std::size_t i = 0; i < line.size(); ++i) {
    if (line[i] != ':') {
      continue;
    }
    if (i + 1 == line.size() || core::is_ascii_space(line[i + 1])) {
      return i;
    }
  }
  return line.find(':');
}

}  // namespace

core::Result<DeviceParseResult> parse_adb_devices(std::string_view output) {
  DeviceParseResult result;
  const auto lines = core::split_text_lines(output);
  bool saw_header = false;

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_number = i + 1;
    const auto trimmed = core::trim_ascii(lines[i]);
    if (trimmed.empty()) {
      continue;
    }
    if (trimmed == "List of devices attached") {
      saw_header = true;
      continue;
    }
    if (trimmed.front() == '*' || starts_with(trimmed, "adb server")) {
      continue;
    }

    const auto tokens = core::split_whitespace(trimmed);
    if (tokens.size() < 2) {
      return parse_error(line_message("adb devices", line_number, "missing state column: '" +
                                                                     abbreviate(trimmed) + "'"),
                         output);
    }

    Device device;
    device.serial = tokens[0];
    device.transport = DeviceTransport::Adb;
    std::size_t property_start = 2;

    if (tokens[1] == "no" && tokens.size() >= 3 && tokens[2] == "permissions") {
      device.raw_state = "no permissions";
      device.state = DeviceState::Unknown;
      result.warnings.push_back(
          "adb: device '" + device.serial +
          "' has no permissions; check udev rules or run as an authorized user");
      property_start = tokens.size();
    } else {
      device.raw_state = tokens[1];
      device.state = device_state_from_token(tokens[1]);
      if (device.state == DeviceState::Unknown) {
        result.warnings.push_back("adb: device '" + device.serial +
                                  "' has unrecognized state '" + tokens[1] + "'");
      }
    }

    parse_properties(tokens, property_start, device, "adb devices", line_number,
                     result.warnings);
    result.devices.push_back(std::move(device));
  }

  if (!saw_header) {
    return parse_error("adb devices: output did not contain the 'List of devices attached' header",
                       output);
  }
  return result;
}

core::Result<DeviceParseResult> parse_fastboot_devices(std::string_view output) {
  DeviceParseResult result;
  const auto lines = core::split_text_lines(output);

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_number = i + 1;
    const auto trimmed = core::trim_ascii(lines[i]);
    if (trimmed.empty() || starts_with(trimmed, "Finished. Total time")) {
      continue;
    }
    if (starts_with(trimmed, "no permissions")) {
      result.warnings.push_back(line_message(
          "fastboot devices", line_number, "device has no permissions; check udev rules"));
      continue;
    }
    const auto tokens = core::split_whitespace(trimmed);
    const bool indented = !lines[i].empty() && core::is_ascii_space(lines[i].front());
    if (indented) {
      // fastboot 34.0.5-debian prints the -l properties on an indented
      // continuation line (" usb:2-3") after the serial/state line. Attach
      // such lines to the previous device; an indented state line still has
      // an empty serial and remains an error.
      bool all_properties = !tokens.empty();
      for (const auto& token : tokens) {
        const std::size_t colon = token.find(':');
        if (colon == std::string::npos || colon == 0) {
          all_properties = false;
          break;
        }
      }
      if (all_properties && !result.devices.empty()) {
        parse_properties(tokens, 0, result.devices.back(), "fastboot devices", line_number,
                         result.warnings);
        continue;
      }
      return parse_error(line_message("fastboot devices", line_number,
                                      "empty serial: '" + abbreviate(trimmed) + "'"),
                         output);
    }

    Device device;
    if (tokens.size() == 1) {
      // Some fastboot versions print only the serial; the state is implied.
      device.serial = tokens[0];
      device.transport = DeviceTransport::Fastboot;
      device.state = DeviceState::Fastboot;
      result.devices.push_back(std::move(device));
      continue;
    }

    device.serial = tokens[0];
    device.transport = DeviceTransport::Fastboot;
    device.raw_state = tokens[1];
    device.state = device_state_from_token(tokens[1]);
    if (device.state == DeviceState::Unknown) {
      result.warnings.push_back("fastboot: device '" + device.serial +
                                "' has unrecognized state '" + tokens[1] + "'");
    }

    parse_properties(tokens, 2, device, "fastboot devices", line_number, result.warnings);
    result.devices.push_back(std::move(device));
  }
  return result;
}

core::Result<GetvarParseResult> parse_getvar(std::string_view output) {
  GetvarParseResult result;
  const auto lines = core::split_text_lines(output);

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_number = i + 1;
    auto content = core::trim_ascii(lines[i]);
    if (content.empty()) {
      continue;
    }

    constexpr std::string_view kBootloaderPrefix = "(bootloader)";
    if (starts_with(content, kBootloaderPrefix)) {
      content = core::trim_ascii(content.substr(kBootloaderPrefix.size()));
    }
    if (content.empty() || starts_with(content, "Finished. Total time") ||
        starts_with(content, "OKAY") || starts_with(content, "FAILED") ||
        starts_with(content, "fastboot: error:") || starts_with(content, "< waiting for")) {
      continue;
    }

    const std::size_t separator = find_getvar_separator(content);
    if (separator == std::string_view::npos) {
      result.warnings.push_back(line_message("fastboot getvar", line_number,
                                              "ignoring unrecognized line '" +
                                                  abbreviate(content) + "'"));
      continue;
    }

    auto key = core::trim_ascii(content.substr(0, separator));
    auto value = core::trim_ascii(content.substr(separator + 1));
    if (key.empty()) {
      result.warnings.push_back(line_message("fastboot getvar", line_number,
                                              "ignoring line with an empty key"));
      continue;
    }
    result.entries.push_back(GetvarEntry{std::string(key), std::string(value)});
  }

  if (result.entries.empty()) {
    return parse_error("fastboot getvar: output contained no key/value pairs", output);
  }
  return result;
}

}  // namespace ft::domain
