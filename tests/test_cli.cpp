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

bool json_context_contains(const nlohmann::json& document, const std::string& needle) {
  for (const auto& item : document["error"]["context"]) {
    if (item.get<std::string>().find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

platform::ProcessResult run_ft(const std::vector<std::string>& args) {
  std::vector<std::string> argv;
  argv.emplace_back(FT_BINARY);
  argv.insert(argv.end(), args.begin(), args.end());
  platform::ProcessOptions options;
  options.timeout = 20s;
  return platform::run(argv, options);
}

std::string ensure_newline(std::string text) {
  if (text.empty() || text.back() != '\n') {
    text.push_back('\n');
  }
  return text;
}

// Fastboot fake that answers both `devices -l` (selection) and `getvar`.
// getvar_stdout/getvar_stderr are written as-is so tests can exercise the real
// pipe-level merge in DeviceService.
std::filesystem::path write_fastboot_getvar_tool(const FakeTools& tools,
                                                 const std::string& devices_output,
                                                 const std::string& getvar_stdout,
                                                 const std::string& getvar_stderr,
                                                 int getvar_exit_code) {
  std::string body = "case \" $* \" in\n";
  body += "  *\" devices -l \"*)\n";
  body += "    cat <<'FT_DEV_EOF'\n" + ensure_newline(devices_output) + "FT_DEV_EOF\n";
  body += "    ;;\n";
  body += "  *\" getvar \"*)\n";
  if (!getvar_stdout.empty()) {
    body += "    cat <<'FT_OUT_EOF'\n" + ensure_newline(getvar_stdout) + "FT_OUT_EOF\n";
  }
  if (!getvar_stderr.empty()) {
    body += "    cat >&2 <<'FT_ERR_EOF'\n" + ensure_newline(getvar_stderr) + "FT_ERR_EOF\n";
  }
  body += "    exit " + std::to_string(getvar_exit_code) + "\n";
  body += "    ;;\n";
  body += "  *) exit 2 ;;\n";
  body += "esac\n";
  return tools.write_script("fastboot", body);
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
      {"wait", "fastboot", "--serial", "SERIAL", "--timeout-ms", "500",
       "--poll-interval-ms", "100", "--json", "--adb-path", adb.string(),
       "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 6);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_FALSE(document["reached"].get<bool>());
  EXPECT_EQ(json_string(document["last_state"]), "device");
  EXPECT_EQ(document["error"]["code"].get<int>(), 6);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Timeout");
  EXPECT_FALSE(document["error"]["context"].empty());
  EXPECT_TRUE(result.stderr_text.empty());
}

TEST(CliWait, HumanTimeoutWritesLastObservationError) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nSERIAL\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result =
      run_ft({"wait", "fastboot", "--serial", "SERIAL", "--timeout-ms", "500",
              "--poll-interval-ms", "100", "--adb-path", adb.string(),
              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 6);
  EXPECT_TRUE(result.stdout_text.empty());
  EXPECT_NE(result.stderr_text.find("timed out waiting for device 'SERIAL'"),
            std::string::npos);
  EXPECT_NE(result.stderr_text.find("last observation"), std::string::npos);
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
  const auto version_document = nlohmann::json::parse(version_after_global.stdout_text);
  EXPECT_EQ(json_string(version_document["version"]), FT_VERSION);
  EXPECT_TRUE(version_after_global.stderr_text.empty());

  const auto version_flag_json = run_ft({"--version", "--json"});
  ASSERT_EQ(version_flag_json.error, platform::ProcessError::None);
  EXPECT_EQ(version_flag_json.exit_code, 0);
  const auto flag_document = nlohmann::json::parse(version_flag_json.stdout_text);
  EXPECT_EQ(json_string(flag_document["version"]), FT_VERSION);
  EXPECT_TRUE(version_flag_json.stderr_text.empty());

  const auto no_args = run_ft({});
  ASSERT_EQ(no_args.error, platform::ProcessError::None);
  EXPECT_EQ(no_args.exit_code, 2);
  EXPECT_NE(no_args.stdout_text.find("devices"), std::string::npos);
}

TEST(CliDevices, NoDevicesReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result =
      run_ft({"devices", "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  EXPECT_NE(result.stderr_text.find("no devices detected"), std::string::npos);
  EXPECT_TRUE(result.stdout_text.empty());
}

TEST(CliDevices, JsonMissingToolErrorGoesToStdout) {
  const auto result = run_ft({"devices", "--json", "--adb-path", "/nonexistent/ft-adb",
                              "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(document["error"]["code"].get<int>(), 3);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "ToolNotFound");
  EXPECT_TRUE(document["error"]["exit_status"].is_null());
  EXPECT_NE(document["error"]["hint"].get<std::string>().find("--adb-path"), std::string::npos);
  EXPECT_TRUE(json_context_contains(document, "command:"));
}

TEST(CliDevices, JsonNonZeroExitContextIncludesStderrTail) {
  FakeTools tools;
  const auto adb = tools.write_script("adb", "printf 'adb: daemon exploded\\n' >&2\nexit 1\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"devices", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(document["error"]["code"].get<int>(), 1);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "NonZeroExit");
  EXPECT_EQ(document["error"]["exit_status"].get<int>(), 1);
  EXPECT_TRUE(json_context_contains(document, "daemon exploded"));
  EXPECT_TRUE(json_context_contains(document, "stderr:"));
}

TEST(CliDevices, JsonUsageErrorGoesToStdout) {
  const auto result = run_ft({"devices", "--not-a-real-option", "--json"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(document["error"]["code"].get<int>(), 2);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Usage");
}

TEST(CliWait, StateOptionAndDurationTimeoutWork) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "SERIAL\tfastboot\n");

  const auto result =
      run_ft({"wait", "--state", "fastboot", "--timeout", "10s", "-s", "SERIAL", "--json",
              "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_TRUE(document["reached"].get<bool>());
  EXPECT_EQ(json_string(document["target"]), "fastboot");
  EXPECT_EQ(json_string(document["last_state"]), "fastboot");
}

TEST(CliWait, ConflictingTimeoutOptionsReturnExitCode2) {
  const auto result =
      run_ft({"wait", "fastboot", "--timeout", "1s", "--timeout-ms", "1000", "--json"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Usage");
}

TEST(CliGetvar, ReadsAllAndMergesStderrValues) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = write_fastboot_getvar_tool(
      tools, "SERIAL\tfastboot\n", "Finished. Total time: 0.001s\n",
      "(bootloader) current-slot: a\n"
      "(bootloader) partition-size:boot_a: 0x4000000\n",
      0);

  const auto result = run_ft({"getvar", "all", "--serial", "SERIAL", "--json", "--adb-path",
                              adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["serial"]), "SERIAL");
  EXPECT_EQ(json_string(document["variable"]), "all");
  ASSERT_EQ(document["entries"].size(), 2u);
  bool found_slot = false;
  bool found_size = false;
  for (const auto& entry : document["entries"]) {
    if (json_string(entry["key"]) == "current-slot") {
      found_slot = true;
      EXPECT_EQ(json_string(entry["value"]), "a");
    }
    if (json_string(entry["key"]) == "partition-size:boot_a") {
      found_size = true;
      EXPECT_EQ(json_string(entry["value"]), "0x4000000");
    }
  }
  EXPECT_TRUE(found_slot);
  EXPECT_TRUE(found_size);
}

TEST(CliGetvar, GetvarAllFixtureIsParsedThroughCli) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = write_fastboot_getvar_tool(
      tools, "SERIAL\tfastboot\n", "Finished. Total time: 0.001s\n",
      read_fixture("getvar.txt"), 0);

  const auto result = run_ft({"getvar", "all", "--serial", "SERIAL", "--json",
                              "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["entries"].size(), 6u);
  bool found_size = false;
  for (const auto& entry : document["entries"]) {
    if (json_string(entry["key"]) == "partition-size:boot_a") {
      found_size = true;
      EXPECT_EQ(json_string(entry["value"]), "0x4000000");
    }
  }
  EXPECT_TRUE(found_size);
}

TEST(CliGetvar, SerialSelectsOneFastbootDeviceAmongMultiple) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nA\tdevice\n");
  const auto fastboot = write_fastboot_getvar_tool(
      tools, "B\tfastboot\n", "(bootloader) current-slot: b\n", "", 0);

  const auto result = run_ft({"getvar", "current-slot", "--serial", "B", "--json",
                              "--adb-path", adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["serial"]), "B");
  ASSERT_EQ(document["entries"].size(), 1u);
  EXPECT_EQ(json_string(document["entries"][0]["value"]), "b");
}

TEST(CliGetvar, HumanOutputPrintsEntries) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = write_fastboot_getvar_tool(
      tools, "SERIAL\tfastboot\n", "Finished. Total time: 0.001s\n",
      "(bootloader) current-slot: a\n", 0);

  const auto result = run_ft({"getvar", "current-slot", "--serial", "SERIAL", "--adb-path",
                              adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  EXPECT_NE(result.stdout_text.find("current-slot: a"), std::string::npos);
}

TEST(CliGetvar, DryRunPrintsOnlyGetvarCommand) {
  const auto result = run_ft({"getvar", "all", "--serial", "SERIAL", "--dry-run", "--json",
                              "--fastboot-path", "/nonexistent/ft-fastboot"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  ASSERT_EQ(result.exit_code, 0) << result.stderr_text;
  const auto document = nlohmann::json::parse(result.stdout_text);
  ASSERT_EQ(document["commands"].size(), 1u);
  EXPECT_EQ(json_string(document["commands"][0][0]), "/nonexistent/ft-fastboot");
  EXPECT_EQ(json_string(document["commands"][0][1]), "-s");
  EXPECT_EQ(json_string(document["commands"][0][2]), "SERIAL");
  EXPECT_EQ(json_string(document["commands"][0][3]), "getvar");
  EXPECT_EQ(json_string(document["commands"][0][4]), "all");
}

TEST(CliGetvar, NoDevicesReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "NoDevice");
}

TEST(CliGetvar, MultipleDevicesWithoutSerialReturnsExitCode5) {
  FakeTools tools;
  const auto adb =
      tools.write_tool("adb", "List of devices attached\nA\tdevice\nB\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 5);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "MultipleDevices");
}

TEST(CliGetvar, MissingSerialReturnsExitCode4) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nA\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"getvar", "all", "--serial", "MISSING", "--json", "--adb-path",
                              adb.string(), "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 4);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "DeviceNotFound");
}

TEST(CliGetvar, AdbDeviceReturnsWrongStateExitCode7) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\nSERIAL\tdevice\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 7);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "WrongDeviceState");
}

TEST(CliGetvar, UnauthorizedReturnsUnauthorizedExitCode7) {
  FakeTools tools;
  const auto adb =
      tools.write_tool("adb", "List of devices attached\nSERIAL\tunauthorized\n");
  const auto fastboot = tools.write_tool("fastboot", "");

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 7);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Unauthorized");
}

TEST(CliGetvar, GetvarFailureIncludesMergedStderrAndExitStatus) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = write_fastboot_getvar_tool(
      tools, "SERIAL\tfastboot\n", "", "fastboot: error: device busy\n", 1);

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "NonZeroExit");
  EXPECT_EQ(document["error"]["exit_status"].get<int>(), 1);
  EXPECT_TRUE(json_context_contains(document, "merged stdout+stderr"));
  EXPECT_TRUE(json_context_contains(document, "device busy"));
}

TEST(CliGetvar, ParseFailureReturnsExitCode8) {
  FakeTools tools;
  const auto adb = tools.write_tool("adb", "List of devices attached\n");
  const auto fastboot = write_fastboot_getvar_tool(tools, "SERIAL\tfastboot\n",
                                                   "noise without colon\n", "", 0);

  const auto result = run_ft({"getvar", "all", "--json", "--adb-path", adb.string(),
                              "--fastboot-path", fastboot.string()});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 8);
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "ParseError");
  EXPECT_TRUE(json_context_contains(document, "noise without colon"));
}

TEST(CliGetvar, InvalidVariableReturnsExitCode2) {
  const auto result = run_ft({"getvar", "bad variable", "--json"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Usage");
}

TEST(CliBasics, InvalidSerialIsRejected) {
  const auto result = run_ft({"--serial", "bad serial", "devices", "--json"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Usage");
  EXPECT_NE(document["error"]["message"].get<std::string>().find("invalid --serial"),
            std::string::npos);
}

TEST(CliBasics, JsonWithoutSubcommandReturnsUsageError) {
  const auto result = run_ft({"--json"});
  ASSERT_EQ(result.error, platform::ProcessError::None);
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.stderr_text.empty());
  const auto document = nlohmann::json::parse(result.stdout_text);
  EXPECT_EQ(json_string(document["error"]["code_name"]), "Usage");
}
