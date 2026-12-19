#include "core/error.h"

namespace ft::core {

ExitCode exit_code_for(ErrorCode code) {
  switch (code) {
    case ErrorCode::Ok:
      return ExitCode::Ok;
    case ErrorCode::Usage:
      return ExitCode::Usage;
    case ErrorCode::ToolNotFound:
      return ExitCode::ToolNotFound;
    case ErrorCode::SpawnFailed:
      return ExitCode::General;
    case ErrorCode::Timeout:
      return ExitCode::Timeout;
    case ErrorCode::Cancelled:
      return ExitCode::Cancelled;
    case ErrorCode::IoError:
      return ExitCode::IoError;
    case ErrorCode::ParseError:
      return ExitCode::ParseError;
    case ErrorCode::NoDevice:
      return ExitCode::DeviceNotFound;
    case ErrorCode::MultipleDevices:
      return ExitCode::MultipleDevices;
    case ErrorCode::DeviceNotFound:
      return ExitCode::DeviceNotFound;
    case ErrorCode::WrongDeviceState:
      return ExitCode::WrongState;
    case ErrorCode::Unauthorized:
      return ExitCode::WrongState;
    case ErrorCode::NonZeroExit:
      return ExitCode::General;
    case ErrorCode::SafetyRefused:
      return ExitCode::SafetyRefused;
    case ErrorCode::UnsafeOutput:
      return ExitCode::ParseError;
    case ErrorCode::Internal:
      return ExitCode::Internal;
  }
  return ExitCode::Internal;
}

std::string_view error_code_name(ErrorCode code) {
  switch (code) {
    case ErrorCode::Ok:
      return "Ok";
    case ErrorCode::Usage:
      return "Usage";
    case ErrorCode::ToolNotFound:
      return "ToolNotFound";
    case ErrorCode::SpawnFailed:
      return "SpawnFailed";
    case ErrorCode::Timeout:
      return "Timeout";
    case ErrorCode::Cancelled:
      return "Cancelled";
    case ErrorCode::IoError:
      return "IoError";
    case ErrorCode::ParseError:
      return "ParseError";
    case ErrorCode::NoDevice:
      return "NoDevice";
    case ErrorCode::MultipleDevices:
      return "MultipleDevices";
    case ErrorCode::DeviceNotFound:
      return "DeviceNotFound";
    case ErrorCode::WrongDeviceState:
      return "WrongDeviceState";
    case ErrorCode::Unauthorized:
      return "Unauthorized";
    case ErrorCode::NonZeroExit:
      return "NonZeroExit";
    case ErrorCode::SafetyRefused:
      return "SafetyRefused";
    case ErrorCode::UnsafeOutput:
      return "UnsafeOutput";
    case ErrorCode::Internal:
      return "Internal";
  }
  return "Internal";
}

}  // namespace ft::core
