#pragma once

#include <string>

namespace ft::core {

// Process exit codes are part of the CLI contract; see docs/cli-core.md.
enum class ExitCode : int {
  Ok = 0,
  General = 1,
  Usage = 2,
  ToolNotFound = 3,
  DeviceNotFound = 4,
  MultipleDevices = 5,
  Timeout = 6,
  WrongState = 7,
  ParseError = 8,
  Cancelled = 9,
  SafetyRefused = 10,
  IoError = 11,
  Internal = 70,
};

struct Error {
  ExitCode code = ExitCode::General;
  std::string message;
  std::string detail;
};

inline int exit_code_value(ExitCode code) {
  return static_cast<int>(code);
}

}  // namespace ft::core
