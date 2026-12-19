#include <gtest/gtest.h>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "platform/process.h"
#include "test_util.h"

using namespace ft;
using namespace std::chrono_literals;

namespace {

class FakeTools {
 public:
  FakeTools() {
    static std::atomic<int> counter{0};
    dir_ = std::filesystem::temp_directory_path() /
           ("ft_cli_test_" + std::to_string(::getpid()) + "_" +
            std::to_string(counter.fetch_add(1)));
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
    std::filesystem::create_directories(dir_);
  }

  ~FakeTools() {
    std::error_code ec;
    std::filesystem::remove_all(dir_, ec);
  }

  FakeTools(const FakeTools&) = delete;
  FakeTools& operator=(const FakeTools&) = delete;

  [[nodiscard]] const std::filesystem::path& dir() const { return dir_; }

  std::filesystem::path write_script(const std::string& name,
                                     const std::string& body) const {
    const std::filesystem::path path = dir_ / name;
    std::ofstream out(path, std::ios::binary);
    out << "#!/bin/sh\n" << body;
    out.close();
    std::filesystem::permissions(path, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::add);
    return path;
  }

  std::filesystem::path write_tool(const std::string& name, const std::string& output) const {
    std::string body = "cat <<'FT_CLI_EOF'\n" + output;
    if (output.empty() || output.back() != '\n') {
      body += '\n';
    }
    body += "FT_CLI_EOF\n";
    return write_script(name, body);
  }

 private:
  std::filesystem::path dir_;
};

std::string json_string(const nlohmann::json& value) {
  return value.get<std::string>();
}

platform::ProcessResult run_ft(const std::vector<std::string>& args) {
  std::vector<std::string> argv;
  argv.emplace_back(FT_BINARY);
  argv.insert(argv.end(), args.begin(), args.end());
  platform::ProcessOptions options;
  options.timeout = 20s;
  return platform::run(argv, options);
}

}  // namespace

TEST(CliDevices, JsonOutputContainsDevicesAndWarnings) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", read_fixture("adb_devices_l.txt"));
  const auto fastboot = tools.write_tool("fastboot", read_fixture("fastboot_devices_l.txt"));

  const auto result = run_ft({"devices", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_TRUE(result.stderr_text.empty());

  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["devices"].size(), 8u);
  ASSERT_EQ(document["warnings"].size(), 3u);

  bool found_adb = false;
  bool found_fastboot = false;
  for (const auto& item : document["devices"]) {
    if (item["serial"] != "R58M123456A") {
      continue;
    }
    const auto transport = json_string(item["transport"]);
    if (transport == "adb") {
      found_adb = true;
      EXPECT_EQ(json_string(item["state"]), "device");
      EXPECT_EQ(json_string(item["raw_state"]), "device");
      EXPECT_EQ(json_string(item["properties"]["model"]), "SM_G950F");
    } else if (transport == "fastboot") {
      found_fastboot = true;
      EXPECT_EQ(json_string(item["state"]), "fastboot");
    }
  }
  EXPECT_TRUE(found_adb);
  EXPECT_TRUE(found_fastboot);
}

TEST(CliDevices, JsonOutputHandlesLongUtf8Warnings) {
  std::string adb_output = "List of devices attached\nSERIAL\tdevice ";
  for (int i = 0; i < 70; ++i) {
    adb_output += "中";
  }
  adb_output += "\n";

  FakeTools tools;
  const auto adb = tools.write_tool("adb", adb_output);
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"devices", "--json", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["devices"].size(), 1u);
  ASSERT_EQ(document["warnings"].size(), 1u);
}

TEST(CliDevices, HumanOutputListsDevices) {
  FakeTools tools;
  const auto adb = tools.write_tool(
      "adb", "List of devices attached\nSERIAL1\tdevice product:foo model:Bar\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"devices", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_NE(result.stdout_text.find("SERIAL"), std::string::npos);
  EXPECT_NE(result.stdout_text.find("SERIAL1"), std::string::npos);
  EXPECT_NE(result.stdout_text.find("device"), std::string::npos);
  EXPECT_NE(result.stdout_text.find("product:foo"), std::string::npos);
  EXPECT_TRUE(result.stderr_text.empty());
}

TEST(CliDevices, GlobalOptionsBeforeSubcommandAlsoWork) {
  FakeTools tools;
  const auto adb = tools.write_tool(
      "adb", "List of devices attached\nSERIAL1\tdevice product:foo model:Bar\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"--adb-path", adb.string(), "--fastboot-path", fastboot.string(), "--json", "devices"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["devices"].size(), 1u);
  EXPECT_EQ(json_string(document["devices"][0]["serial"]), "SERIAL1");
}

TEST(CliDevices, DryRunPrintsCommandsWithoutExecuting) {
  const auto result = run_ft({"devices", "--dry-run", "--adb-path", "/nonexistent/ft-adb",
                              "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_NE(result.stdout_text.find("/nonexistent/ft-adb devices -l"), std::string::npos);
  EXPECT_NE(result.stdout_text.find("/nonexistent/ft-fastboot devices -l"), std::string::npos);

  const auto json_result =
      run_ft({"devices", "--dry-run", "--json", "--adb-path", "/nonexistent/ft-adb",
              "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(json_result.error, platform::ProcessError::None);
  ASSERT_EQ(json_result.exit_code, 0) << json_result.stderr_text;
  const auto document = nlohmann::json::parse(json_result.stdout_text);
  ASSERT_EQ(document["commands"].size(), 2u);
  EXPECT_EQ(json_string(document["commands"][0][0]), "/nonexistent/ft-adb");
  EXPECT_EQ(json_string(document["commands"][1][0]), "/nonexistent/ft-fastboot");
}

TEST(CliDevices, DryRunJsonSanitizesInvalidUtf8Arguments) {
  std::string bad_devices = "/tmp/ft-bad-adb";
  bad_devices.push_back(static_cast<char>(0xFF));

  const auto result = run_ft(
      {"devices", "--dry-run", "--json", "--adb-path", bad_devices,
       "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["commands"].size(), 2u);
  EXPECT_FALSE(json_string(document["commands"][0][0]).empty());
}

TEST(CliDevices, ToolFailureReturnsExitCode1) {
  FakeTools tools;
  const auto adb = tools.write_script(
      "adb", "printf 'adb: error: cannot start server\\n' >&2\nexit 1\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"devices", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_NE(result.stderr_text.find("adb exited with status 1"), std::string::npos);
  EXPECT_NE(result.stderr_text.find("cannot start server"), std::string::npos);
}

TEST(CliDevices, HelpExitsZero) {
  const auto result = run_ft({"devices", "--help"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_NE(result.stdout_text.find("List devices visible to adb and fastboot"),
            std::string::npos);
}

TEST(CliDevices, MissingToolReturnsExitCode3) {
  FakeTools tools;
  const auto fastboot = tools.write_tool("fastboot", "");
  const auto missing = tools.dir() / "missing-adb";

  const auto result = run_ft(
      {"devices", "--adb-path", missing.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_NE(result.stderr_text.find("adb is not available"), std::string::npos);
}

TEST(CliDevices, ParseFailureReturnsExitCode8) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "garbage output\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"devices", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 8);
  EXPECT_NE(result.stderr_text.find("List of devices attached"), std::string::npos);
  EXPECT_NE(result.stderr_text.find("garbage output"), std::string::npos);
}

TEST(CliDevices, SerialFiltersDevices) {
  FakeTools tools;
  const auto adb = tools.write_tool(
      "adb", "List of devices attached\nA\tdevice product:foo\nB\toffline\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result =
      run_ft({"--serial", "A", "devices", "--json", "--adb-path", adb.string(),
              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["devices"].size(), 1u);
  EXPECT_EQ(json_string(document["devices"][0]["serial"]), "A");
}

TEST(CliDevices, UnknownSerialReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nA\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"devices", "--serial", "MISSING", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  EXPECT_NE(result.stderr_text.find("MISSING"), std::string::npos);
  EXPECT_NE(result.stderr_text.find("A"), std::string::npos);
}

TEST(CliWait, ReachesTargetAndWritesJson) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "SERIAL\tfastboot\n");

  const auto result = run_ft({"wait", "fastboot", "--serial", "SERIAL", "--json",
                              "--adb-path", adb.string(), "--fastboot-path",
                              fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_TRUE(document["reached"].get<bool>());
  EXPECT_EQ(json_string(document["serial"]), "SERIAL");
  EXPECT_EQ(json_string(document["target"]), "fastboot");
  EXPECT_EQ(json_string(document["last_state"]), "fastboot");
  EXPECT_EQ(document["polls"].get<int>(), 1);
  EXPECT_TRUE(document["warnings"].empty());
}

TEST(CliWait, HumanOutputOnSuccess) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "SERIAL\tfastboot\n");

  const auto result = run_ft({"wait", "fastboot", "--serial", "SERIAL", "--adb-path",
                              adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_NE(result.stdout_text.find("device 'SERIAL' is in state 'fastboot'"),
            std::string::npos);
}

TEST(CliWait, SingleDeviceWithoutSerialIsSelectedAndMatchesDeviceState) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nSERIAL\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"wait", "device", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_NE(result.stdout_text.find("device 'SERIAL' is in state 'device'"),
            std::string::npos);
}

TEST(CliWait, MultipleDevicesWithoutSerialReturnsExitCode5) {
  FakeTools tools;
  const auto adb = tools.write_tool(
      "adb", "List of devices attached\nA\tdevice\nB\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"wait", "fastboot", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 5);
  EXPECT_NE(result.stderr_text.find("A"), std::string::npos);
  EXPECT_NE(result.stderr_text.find("B"), std::string::npos);
}

TEST(CliWait, NoDevicesReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"wait", "fastboot", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  EXPECT_NE(result.stderr_text.find("no devices detected"), std::string::npos);
}

TEST(CliWait, MissingSerialReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nA\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"wait", "fastboot", "--serial", "MISSING", "--adb-path",
                              adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  EXPECT_NE(result.stderr_text.find("MISSING"), std::string::npos);
}

TEST(CliWait, TimeoutReturnsExitCode6AndLastObservation) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nSERIAL\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft(
      {"wait", "fastboot", "--serial", "SERIAL", "--timeout-ms", "200",
       "--poll-interval-ms", "100", "--json", "--adb-path", adb.string(),
       "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 6);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_FALSE(document["reached"].get<bool>());
  EXPECT_EQ(json_string(document["last_state"]), "device");
  EXPECT_NE(result.stderr_text.find("timed out waiting for device 'SERIAL'"),
            std::string::npos);
}

TEST(CliWait, DryRunPrintsObservationCommandsWithoutExecuting) {
  const auto result = run_ft({"wait", "fastboot", "--dry-run", "--json", "--adb-path",
                              "/nonexistent/ft-adb", "--fastboot-path",
                              "/nonexistent/ft-fastboot"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["commands"].size(), 2u);
  EXPECT_EQ(json_string(document["commands"][0][0]), "/nonexistent/ft-adb");

  const auto text_result =
      run_ft({"wait", "fastboot", "--dry-run", "--adb-path", "/nonexistent/ft-adb",
              "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(text_result.error, platform::ProcessError::None);
  ASSERT_EQ(text_result.exit_code, 0) << text_result.stderr_text;
  EXPECT_NE(text_result.stdout_text.find("/nonexistent/ft-adb devices -l"),
            std::string::npos);
}

TEST(CliWait, FastbootdTargetIsRejectedUntilObservable) {
  const auto result = run_ft({"wait", "fastbootd"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_NE(result.stderr_text.find("fastbootd"), std::string::npos);
  EXPECT_NE(result.stderr_text.find("not observable"), std::string::npos);
}

TEST(CliWait, InvalidTargetReturnsExitCode2) {
  const auto result = run_ft({"wait", "mystery"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_NE(result.stderr_text.find("invalid target state"), std::string::npos);
}

TEST(CliWait, PollIntervalBelowMinimumReturnsExitCode2) {
  const auto result = run_ft({"wait", "fastboot", "--poll-interval-ms", "10"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_NE(result.stderr_text.find("100"), std::string::npos);
}

TEST(CliBasics, VersionAndNoArguments) {
  const auto version = run_ft({"version"});
  ASSERT_EQ(version.error, platform::ProcessError::None);
  EXPECT_EQ(version.exit_code, 0);
  EXPECT_NE(version.stdout_text.find(std::string("ft ") + FT_VERSION), std::string::npos);

  const auto version_after_global = run_ft({"version", "--json"});
  ASSERT_EQ(version_after_global.error, platform::ProcessError::None);
  EXPECT_EQ(version_after_global.exit_code, 0);
  EXPECT_NE(version_after_global.stdout_text.find(std::string("ft ") + FT_VERSION),
            std::string::npos);

  const auto no_args = run_ft({});
  ASSERT_EQ(no_args.error, platform::ProcessError::None);
  EXPECT_EQ(no_args.exit_code, 2);
  EXPECT_NE(no_args.stdout_text.find("devices"), std::string::npos);
}
