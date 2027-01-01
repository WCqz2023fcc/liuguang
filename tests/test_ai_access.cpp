#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "ai/ai_dsh.h"
#include "ai/ai_paths.h"
#include "ai/ai_profile.h"
#include "ai/ai_settings.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

Paths test_paths(const ft::test::TempDir& dir) {
  return Paths::for_data_dir(dir.path);
}

}  // namespace

TEST(AiAccess, DefaultsToStandardAndPersistsLevel) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  SettingsLoadResult loaded = load_settings(paths);
  ASSERT_TRUE(loaded.ok);
  EXPECT_EQ(loaded.settings.access_level, AccessLevel::Standard);
  EXPECT_EQ(access_level_token(loaded.settings.access_level), "standard");
  EXPECT_EQ(access_level_label(loaded.settings.access_level), "标准");

  Settings settings;
  settings.api_source = ApiSource::Byok;
  settings.model = "mock-model";
  ASSERT_TRUE(save_settings(paths, settings, "key").ok);
  const SettingsSaveResult saved = set_access_level(paths, AccessLevel::Extended);
  ASSERT_TRUE(saved.ok) << saved.error;
  loaded = load_settings(paths);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_EQ(loaded.settings.access_level, AccessLevel::Extended);
  EXPECT_EQ(loaded.settings.model, "mock-model");
  EXPECT_EQ(read_api_key(paths), "key");

  EXPECT_TRUE(access_level_from_token("full").has_value());
  EXPECT_EQ(*access_level_from_token("full"), AccessLevel::Full);
  EXPECT_FALSE(access_level_from_token("unsafe").has_value());
}

TEST(AiAccess, InvalidPersistedLevelIsRejected) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  ft::test::write_text(
      paths.settings_file(),
      R"({"version":1,"enabled":false,"base_url":"","model":"m","api_source":"byok","access_level":"root"})");
  const SettingsLoadResult loaded = load_settings(paths);
  EXPECT_FALSE(loaded.ok);
  EXPECT_NE(loaded.error.find("文件访问权限"), std::string::npos);
}

TEST(AiAccess, StandardAndExtendedOverlaysKeepShellToolsDisabled) {
  for (const AccessLevel level : {AccessLevel::Standard, AccessLevel::Extended}) {
    Settings settings;
    settings.api_source = ApiSource::Byok;
    settings.model = "mock-model";
    settings.access_level = level;
    const std::string overlay = build_model_overlay(settings, true);
    EXPECT_EQ(overlay.find("danger-full-access"), std::string::npos);
    EXPECT_EQ(overlay.find("\"tool-bash\""), std::string::npos);
    EXPECT_EQ(overlay.find("\"tool-fs\""), std::string::npos);
  }
}

TEST(AiAccess, FullOverlayEnablesFileAndShellToolsWithDangerFullAccess) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  Settings settings;
  settings.api_source = ApiSource::Byok;
  settings.model = "mock-model";
  settings.access_level = AccessLevel::Full;
  const ProfileResult written = write_model_overlay(paths, settings, true);
  ASSERT_TRUE(written.ok) << written.error;
  const std::string overlay = ft::test::read_text(paths.overlay_file());
  EXPECT_NE(overlay.find("\"mode\": \"danger-full-access\""), std::string::npos);
  EXPECT_NE(overlay.find("\"workspaceRoot\""), std::string::npos);
  EXPECT_NE(overlay.find("\"id\": \"approval\""), std::string::npos);
  EXPECT_NE(overlay.find("\"tool-fs\""), std::string::npos);
  EXPECT_NE(overlay.find("\"tool-fs-search\""), std::string::npos);
#ifdef _WIN32
  EXPECT_NE(overlay.find("\"tool-pwsh\""), std::string::npos);
#else
  EXPECT_NE(overlay.find("\"tool-bash\""), std::string::npos);
#endif
  EXPECT_NE(overlay.find("当前文件访问权限为完全权限"), std::string::npos);

  // The plugin stays the single role prompt; Full adds only a short access
  // notice on top of it instead of duplicating the brush-assistant persona.
  Settings fallback = settings;
  const std::string fallback_overlay = build_model_overlay(fallback, false);
  EXPECT_NE(fallback_overlay.find("当前文件访问权限为完全权限"), std::string::npos);
  EXPECT_EQ(fallback_overlay.find("不要运行 shell"), std::string::npos);
}

TEST(AiAccess, BuiltinPromptDescribesEachLevel) {
  const std::string standard = builtin_system_prompt(AccessLevel::Standard);
  EXPECT_NE(standard.find("当前文件访问权限为标准"), std::string::npos);
  EXPECT_NE(standard.find("不要运行 shell"), std::string::npos);

  const std::string extended = builtin_system_prompt(AccessLevel::Extended);
  EXPECT_NE(extended.find("当前文件访问权限为扩展"), std::string::npos);
  EXPECT_NE(extended.find("可读取任意本地文件"), std::string::npos);
  EXPECT_NE(extended.find("不要运行 shell"), std::string::npos);

  const std::string full = builtin_system_prompt(AccessLevel::Full);
  EXPECT_NE(full.find("当前文件访问权限为完全权限"), std::string::npos);
  EXPECT_NE(full.find("可读写任意本地文件并执行命令"), std::string::npos);
  EXPECT_NE(full.find("不得用命令绕过确认"), std::string::npos);
  EXPECT_EQ(full.find("不要运行 shell"), std::string::npos);
}

TEST(AiAccess, DshArgvAndEnvironmentCarryPermissionLevel) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  const std::vector<std::string> standard = build_dsh_argv(paths, false, "");
  const auto permission_mode = [](const std::vector<std::string>& argv) -> std::string {
    for (std::size_t index = 0; index + 1 < argv.size(); ++index) {
      if (argv[index] == "--permission-mode") {
        return argv[index + 1];
      }
    }
    return {};
  };
  EXPECT_EQ(permission_mode(standard), "workspace-write");
  const std::vector<std::string> full =
      build_dsh_argv(paths, false, "", AccessLevel::Full);
  EXPECT_EQ(permission_mode(full), "danger-full-access");

  const DshEnvironment environment = build_dsh_environment(
      paths, "http://127.0.0.1:1234", "bridge-token", "secret-api-key",
      AccessLevel::Full);
  const auto value_of = [&environment](const std::string& name) -> std::string {
    for (const auto& [key, value] : environment.set) {
      if (key == name) {
        return value;
      }
    }
    return {};
  };
  EXPECT_EQ(value_of("LIUGUANG_AI_ACCESS_LEVEL"), "full");
}

TEST(AiAccess, ToolDescriptionsFollowCurrentFileAccessLevel) {
  ft::test::TempDir dir;
  ASSERT_TRUE(ensure_profile(test_paths(dir)).ok);
  const std::string plugin = tool_plugin_source();
  EXPECT_NE(plugin.find("In Standard file access"), std::string::npos);
  EXPECT_NE(plugin.find("In Extended and Full file access"), std::string::npos);
  EXPECT_NE(plugin.find("LIUGUANG_AI_ACCESS_LEVEL"), std::string::npos);
}
