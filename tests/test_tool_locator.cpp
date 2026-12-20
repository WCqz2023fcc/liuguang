#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>

#include "platform/host.h"
#include "services/tool_locator.h"

using ft::services::ToolLocator;

namespace {

const std::filesystem::path kProjectTools = "/project/tools/platform-tools/linux";
const std::filesystem::path kConfiguredTools = "/configured/platform-tools";

std::string expected_path(const std::filesystem::path& path) {
  return ft::platform::path_to_utf8(path);
}

}  // namespace

TEST(ToolLocator, ExplicitPathWinsOverProjectAndConfiguredDirectories) {
  ToolLocator locator(kProjectTools, kConfiguredTools, ".exe",
                      [](const std::filesystem::path&) { return true; });
  const std::optional<std::string> explicit_path{"C:\\custom\\adb.exe"};
  EXPECT_EQ(locator.resolve("adb", explicit_path), *explicit_path);
  EXPECT_EQ(locator.resolve("adb", std::optional<std::string>("")), "");
}

TEST(ToolLocator, ProjectToolsWinOverConfiguredDirectoryAndPath) {
  const std::filesystem::path project_tool = kProjectTools / "adb.exe";
  const std::filesystem::path configured_tool = kConfiguredTools / "adb.exe";
  ToolLocator locator(kProjectTools, kConfiguredTools, ".exe",
                      [&](const std::filesystem::path& path) {
                        return path == project_tool || path == configured_tool;
                      });
  EXPECT_EQ(locator.resolve("adb", std::nullopt), expected_path(project_tool));
}

TEST(ToolLocator, ConfiguredDirectoryIsUsedWhenProjectToolsAreAbsent) {
  const std::filesystem::path configured_tool = kConfiguredTools / "adb.exe";
  ToolLocator locator(kProjectTools, kConfiguredTools, ".exe",
                      [&](const std::filesystem::path& path) {
                        return path == configured_tool;
                      });
  EXPECT_EQ(locator.resolve("adb", std::nullopt), expected_path(configured_tool));
}

TEST(ToolLocator, FallsBackToBareNameForPathLookup) {
  ToolLocator locator(kProjectTools, kConfiguredTools, "",
                      [](const std::filesystem::path&) { return false; });
  EXPECT_EQ(locator.resolve("python", std::nullopt), "python");
}
