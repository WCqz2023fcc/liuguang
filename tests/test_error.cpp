#include <gtest/gtest.h>

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.h"
#include "core/result.h"

using ft::core::ErrorCode;
using ft::core::ExitCode;

TEST(ErrorCodeMapping, MapsEveryCodeToExitCodeAndStableName) {
  struct Case {
    ErrorCode code;
    ExitCode exit_code;
    std::string_view name;
  };
  const std::vector<Case> cases{
      {ErrorCode::Ok, ExitCode::Ok, "Ok"},
      {ErrorCode::Usage, ExitCode::Usage, "Usage"},
      {ErrorCode::ToolNotFound, ExitCode::ToolNotFound, "ToolNotFound"},
      {ErrorCode::SpawnFailed, ExitCode::General, "SpawnFailed"},
      {ErrorCode::Timeout, ExitCode::Timeout, "Timeout"},
      {ErrorCode::Cancelled, ExitCode::Cancelled, "Cancelled"},
      {ErrorCode::IoError, ExitCode::IoError, "IoError"},
      {ErrorCode::ParseError, ExitCode::ParseError, "ParseError"},
      {ErrorCode::NoDevice, ExitCode::DeviceNotFound, "NoDevice"},
      {ErrorCode::MultipleDevices, ExitCode::MultipleDevices, "MultipleDevices"},
      {ErrorCode::DeviceNotFound, ExitCode::DeviceNotFound, "DeviceNotFound"},
      {ErrorCode::WrongDeviceState, ExitCode::WrongState, "WrongDeviceState"},
      {ErrorCode::Unauthorized, ExitCode::WrongState, "Unauthorized"},
      {ErrorCode::NonZeroExit, ExitCode::General, "NonZeroExit"},
      {ErrorCode::SafetyRefused, ExitCode::SafetyRefused, "SafetyRefused"},
      {ErrorCode::UnsafeOutput, ExitCode::ParseError, "UnsafeOutput"},
      {ErrorCode::Internal, ExitCode::Internal, "Internal"},
  };
  ASSERT_EQ(cases.size(), 17u);

  std::set<std::string> names;
  for (const auto& item : cases) {
    EXPECT_EQ(ft::core::exit_code_for(item.code), item.exit_code)
        << "code_name=" << item.name;
    EXPECT_EQ(ft::core::error_code_name(item.code), item.name);
    EXPECT_EQ(ft::core::exit_code_value(item.code),
              static_cast<int>(item.exit_code));
    EXPECT_TRUE(names.insert(std::string(item.name)).second);
  }
  EXPECT_EQ(names.size(), cases.size());
}

TEST(ErrorCodeMapping, ExitCodeNumbersAreStable) {
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::Ok), 0);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::General), 1);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::Usage), 2);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::ToolNotFound), 3);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::DeviceNotFound), 4);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::MultipleDevices), 5);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::Timeout), 6);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::WrongState), 7);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::ParseError), 8);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::Cancelled), 9);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::SafetyRefused), 10);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::IoError), 11);
  EXPECT_EQ(ft::core::exit_code_value(ExitCode::Internal), 70);
}

TEST(ResultVoid, DistinguishesSuccessAndError) {
  ft::core::Result<void> success;
  EXPECT_TRUE(success.ok());
  EXPECT_TRUE(static_cast<bool>(success));

  ft::core::Result<void> failure{
      ft::core::Error{ErrorCode::SafetyRefused, "refused", "confirm first"}};
  EXPECT_FALSE(failure.ok());
  EXPECT_FALSE(static_cast<bool>(failure));
  EXPECT_EQ(failure.error().code, ErrorCode::SafetyRefused);
  EXPECT_EQ(failure.error().message, "refused");
}

TEST(ErrorCodeMapping, ErrorCarriesStructuredFields) {
  const ft::core::Error error{ErrorCode::ToolNotFound, "tool missing", "install it",
                              {"command: adb devices", "stderr:\nboom"}, 127};
  EXPECT_EQ(error.code, ErrorCode::ToolNotFound);
  EXPECT_EQ(error.message, "tool missing");
  EXPECT_EQ(error.hint, "install it");
  ASSERT_EQ(error.context.size(), 2u);
  EXPECT_EQ(error.context[0], "command: adb devices");
  EXPECT_EQ(error.context[1], "stderr:\nboom");
  ASSERT_TRUE(error.exit_status.has_value());
  EXPECT_EQ(*error.exit_status, 127);
}
