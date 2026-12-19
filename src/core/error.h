#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ft::core {

// Stable error kinds. Multiple kinds may map to the same CLI exit code.
enum class ErrorCode {
  Ok,
  Usage,
  ToolNotFound,
  SpawnFailed,
  Timeout,
  Cancelled,
  IoError,
  ParseError,
  NoDevice,
  MultipleDevices,
  DeviceNotFound,
  WrongDeviceState,
  Unauthorized,
  NonZeroExit,
  SafetyRefused,
  UnsafeOutput,
  Internal,
};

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

ExitCode exit_code_for(ErrorCode code);
std::string_view error_code_name(ErrorCode code);

inline int exit_code_value(ExitCode code) {
  return static_cast<int>(code);
}

inline int exit_code_value(ErrorCode code) {
  return static_cast<int>(exit_code_for(code));
}

struct Error {
  ErrorCode code = ErrorCode::Internal;
  std::string message;
  std::string hint;
  // Raw tool output tails, commands, detected serials and similar bounded
  // diagnostics. Never meant to be interpreted as a UI message.
  std::vector<std::string> context;
  // Underlying child process exit status when it is relevant.
  std::optional<int> exit_status;

  Error() = default;
  Error(ErrorCode code_value, std::string message_value, std::string hint_value = {},
        std::vector<std::string> context_value = {},
        std::optional<int> exit_status_value = std::nullopt)
      : code(code_value),
        message(std::move(message_value)),
        hint(std::move(hint_value)),
        context(std::move(context_value)),
        exit_status(exit_status_value) {}
};

}  // namespace ft::core
