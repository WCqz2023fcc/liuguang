#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"
#include "domain/device.h"

namespace ft::domain {

struct DeviceParseResult {
  std::vector<Device> devices;
  std::vector<std::string> warnings;
};

struct GetvarEntry {
  std::string key;
  std::string value;
};

struct GetvarParseResult {
  std::vector<GetvarEntry> entries;
  std::vector<std::string> warnings;
};

// Input must already be sanitized UTF-8 text (the process layer does this).
//
// parse_adb_devices: skips blank lines, the "List of devices attached" header
// and adb daemon/server messages. The header is required, so an error text
// without a header cannot be mistaken for a device list. A malformed line is
// an error. Unknown device states become DeviceState::Unknown with a warning.
//
// parse_fastboot_devices: an empty output is a valid empty list. Every
// non-empty line must have at least serial and state columns; additional
// columns are optional. An empty serial or unknown state is handled as an
// error/warning respectively.
//
// parse_getvar: accepts "(bootloader) key: value" and "key: value". Keys such
// as "partition-size:boot_a" are preserved; the separator is the first colon
// followed by whitespace or end-of-line (falling back to the first colon).
// Output without any key/value pair is an error.
core::Result<DeviceParseResult> parse_adb_devices(std::string_view output);
core::Result<DeviceParseResult> parse_fastboot_devices(std::string_view output);
core::Result<GetvarParseResult> parse_getvar(std::string_view output);

}  // namespace ft::domain
