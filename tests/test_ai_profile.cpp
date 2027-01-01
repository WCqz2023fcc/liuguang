#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "ai/ai_dsh.h"
#include "ai/ai_official.h"
#include "ai/ai_paths.h"
#include "ai/ai_profile.h"
#include "ai/ai_settings.h"
#include "platform/host.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

bool contains(const std::vector<std::string>& values, const std::string& needle) {
  return std::find(values.begin(), values.end(), needle) != values.end();
}

bool contains_text(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

}  // namespace

TEST(AiProfile, CreatesOwnProfileAndToolBundle) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  const ProfileResult result = ensure_profile(paths);
  ASSERT_TRUE(result.ok) << result.error;

  const std::string manifest = ft::test::read_text(paths.profile_dir() / "package.json");
  EXPECT_NE(manifest.find("\"@deepseek-ai/dsh-base\""), std::string::npos);
  EXPECT_NE(manifest.find("\"@deepseek-ai/dsh-headless\""), std::string::npos);
  EXPECT_NE(manifest.find("\"liuguang-dsh-tools\""), std::string::npos);
  EXPECT_NE(manifest.find("\"liuguang-dsh-assistant-prompt\""), std::string::npos);
  EXPECT_TRUE(assistant_prompt_bundle_installed(paths));
  EXPECT_TRUE(assistant_prompt_switch_enabled(paths));
  EXPECT_TRUE(assistant_prompt_active(paths, true));

  const std::string patch =
      ft::test::read_text(paths.profile_dir() / "node_modules" / "liuguang-dsh-tools" /
                          "cordis.patch.yml");
  EXPECT_NE(patch.find("tool-bash"), std::string::npos);
  EXPECT_NE(patch.find("disabled: true"), std::string::npos);
  EXPECT_NE(patch.find("liuguang-dsh-tools"), std::string::npos);
  EXPECT_NE(patch.find("includeHarnessIdentity: false"), std::string::npos);
  EXPECT_EQ(patch.find("personaPrefix"), std::string::npos);

  const std::string profile_patch = ft::test::read_text(paths.profile_dir() / "cordis.patch.yml");
  EXPECT_NE(profile_patch.find("session-persistence-jsonl"), std::string::npos);
  EXPECT_NE(profile_patch.find("compression: none"), std::string::npos);
  EXPECT_NE(profile_patch.find("root: '"), std::string::npos);

  const std::string plugin = ft::test::read_text(
      paths.profile_dir() / "node_modules" / "liuguang-dsh-tools" / "index.js");
  for (const char* tool :
       {"liuguang_device_state", "liuguang_parse_package", "liuguang_recent_logs",
        "liuguang_backup", "liuguang_flash", "liuguang_erase", "liuguang_reboot"}) {
    EXPECT_NE(plugin.find(tool), std::string::npos) << tool;
  }
  EXPECT_NE(plugin.find(kBridgeUrlEnv), std::string::npos);
  EXPECT_NE(plugin.find(kBridgeTokenEnv), std::string::npos);
  EXPECT_NE(plugin.find("Live-query the currently selected Android device"),
            std::string::npos);
  EXPECT_NE(plugin.find("only a timestamped snapshot"), std::string::npos);
  EXPECT_NE(plugin.find("Liuguang chooses adb or fastboot commands from the "
                        "device"),
            std::string::npos);
  EXPECT_NE(plugin.find("External files dragged into the chat are imported into "
                        "the AI workspace"),
            std::string::npos);
  EXPECT_EQ(plugin.find("child_process"), std::string::npos);
  EXPECT_EQ(plugin.find("exec("), std::string::npos);

  const std::filesystem::path prompt_dir =
      paths.profile_dir() / "node_modules" / "liuguang-dsh-assistant-prompt";
  EXPECT_TRUE(std::filesystem::is_regular_file(prompt_dir / "index.js"));
  EXPECT_TRUE(std::filesystem::is_regular_file(prompt_dir / "cordis.patch.yml"));
  EXPECT_NE(ft::test::read_text(prompt_dir / "prompt.js")
                .find("liuguang:assistant-instructions"), std::string::npos);
}

TEST(AiProfile, KeepsLaterInstalledBundlesAfterRequiredBundles) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);
  const std::filesystem::path manifest_path = paths.profile_dir() / "package.json";
  std::string manifest = ft::test::read_text(manifest_path);
  const std::string marker = "\"liuguang-dsh-tools\"";
  const std::size_t position = manifest.find(marker);
  ASSERT_NE(position, std::string::npos);
  manifest.insert(position + marker.size(), ", \"example-prompt-plugin\"");
  ft::test::write_text(manifest_path, manifest);

  ASSERT_TRUE(ensure_profile(paths).ok);
  const std::string updated = ft::test::read_text(manifest_path);
  const std::size_t required = updated.find("\"liuguang-dsh-tools\"");
  const std::size_t extra = updated.find("\"example-prompt-plugin\"");
  ASSERT_NE(required, std::string::npos);
  ASSERT_NE(extra, std::string::npos);
  EXPECT_LT(required, extra);
  EXPECT_EQ(updated.find("\"example-prompt-plugin\""),
            updated.rfind("\"example-prompt-plugin\""));
}

TEST(AiProfile, ModelOverlayContainsEndpointButNotApiKey) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.base_url = "http://127.0.0.1:18080/v1";
  settings.model = "mock-model";
  const ProfileResult result = write_model_overlay(paths, settings);
  ASSERT_TRUE(result.ok) << result.error;

  const std::string overlay = ft::test::read_text(paths.overlay_file());
  EXPECT_NE(overlay.find("\"llm-pi-ai\""), std::string::npos);
  EXPECT_NE(overlay.find("\"apiKeyEnv\": \"LIUGUANG_AI_API_KEY\""), std::string::npos);
  EXPECT_NE(overlay.find("\"baseURL\": \"http://127.0.0.1:18080/v1\""), std::string::npos);
  EXPECT_NE(overlay.find("\"model\": \"mock-model\""), std::string::npos);
  EXPECT_EQ(overlay.find("secret-api-key"), std::string::npos);
  EXPECT_EQ(overlay.find("api_key"), std::string::npos);
  EXPECT_NE(overlay.find("\"includeHarnessIdentity\": false"), std::string::npos);
  EXPECT_NE(overlay.find("\"includeRuntimeContext\": false"), std::string::npos);
  EXPECT_NE(overlay.find("你是流光（Liuguang）的刷机助手"), std::string::npos);
}

TEST(AiProfile, EmptyBaseUrlUsesDefaultDeepSeekEndpointInOverlay) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.model = "deepseek-chat";
  const ProfileResult result = write_model_overlay(paths, settings);
  ASSERT_TRUE(result.ok) << result.error;
  const std::string overlay = ft::test::read_text(paths.overlay_file());
  EXPECT_NE(overlay.find("\"baseURL\": \"https://api.deepseek.com/v1\""),
            std::string::npos);
  EXPECT_NE(overlay.find("\"model\": \"deepseek-chat\""), std::string::npos);
}

TEST(AiProfile, OfficialSourceOverlayUsesOfficialEndpointWithoutRetries) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::OfficialQuota;
  settings.base_url = "https://byok.example.com/v1";
  settings.model = "deepseek-flash";
  const ProfileResult result = write_model_overlay(paths, settings);
  ASSERT_TRUE(result.ok) << result.error;

  const std::string overlay = ft::test::read_text(paths.overlay_file());
  EXPECT_NE(overlay.find("\"displayName\": \"流光限额 API（官方）\""),
            std::string::npos);
  EXPECT_NE(overlay.find("\"baseURL\": \"" + official_base_url() + "\""),
            std::string::npos);
  EXPECT_EQ(overlay.find("https://byok.example.com/v1"), std::string::npos);
  EXPECT_NE(overlay.find("\"retryPolicy\""), std::string::npos);
  EXPECT_NE(overlay.find("\"maxRetries\": 0"), std::string::npos);
  EXPECT_NE(overlay.find("\"model\": \"deepseek-flash\""), std::string::npos);
  EXPECT_TRUE(prompt_plugin_forced(settings));
}

TEST(AiProfile, PromptPluginAndHostFallbackContributeExactlyOneRolePrompt) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  Settings settings;
  settings.api_source = ApiSource::Byok;
  settings.model = "mock-model";
  settings.base_url = "http://127.0.0.1:18080/v1";

  const std::string active = build_model_overlay(settings, true);
  EXPECT_NE(active.find("\"personaPrefix\": \"\""), std::string::npos);
  EXPECT_EQ(active.find("你是流光（Liuguang）的刷机助手"), std::string::npos);

  const std::string fallback = build_model_overlay(settings, false);
  EXPECT_NE(fallback.find("你是流光（Liuguang）的刷机助手"), std::string::npos);
  EXPECT_NE(fallback.find("带采集时间的“当前设备”上下文快照"), std::string::npos);
  EXPECT_NE(fallback.find("必须先调用 liuguang_device_state 重新读取"),
            std::string::npos);
  EXPECT_NE(fallback.find("拖入的外部文件会由流光导入 AI 工作区"),
            std::string::npos);
  EXPECT_NE(fallback.find("liuguang_reboot 会按设备当前 ADB/Fastboot 模式选择"),
            std::string::npos);
  EXPECT_NE(fallback.find("每次重启后先调用 liuguang_device_state 确认当前模式再继续"),
            std::string::npos);
  EXPECT_NE(fallback.find("工具自身也会等待同一序列号进入目标模式"),
            std::string::npos);
  EXPECT_NE(fallback.find("\"includeHarnessIdentity\": false"), std::string::npos);

  ASSERT_TRUE(ensure_profile(paths).ok);
  EXPECT_TRUE(assistant_prompt_active(paths, true));
  ASSERT_TRUE(set_assistant_prompt_enabled(paths, false).ok);
  EXPECT_FALSE(assistant_prompt_switch_enabled(paths));
  EXPECT_FALSE(assistant_prompt_active(paths, true));
  EXPECT_FALSE(assistant_prompt_active(paths, false));
  ASSERT_TRUE(set_assistant_prompt_enabled(paths, true).ok);
  EXPECT_TRUE(assistant_prompt_active(paths, true));
}

TEST(AiProfile, PromptSwitchPreservesUnrelatedProfileRows) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);
  const std::filesystem::path patch_path = paths.profile_dir() / "cordis.patch.yml";
  std::string patch = ft::test::read_text(patch_path);
  patch += "\n- id: user-custom-row\n  config:\n    answer: 42\n";
  ft::test::write_text(patch_path, patch);

  ASSERT_TRUE(set_assistant_prompt_enabled(paths, false).ok);
  const std::string disabled = ft::test::read_text(patch_path);
  EXPECT_NE(disabled.find("user-custom-row"), std::string::npos);
  EXPECT_NE(disabled.find("answer: 42"), std::string::npos);
  EXPECT_NE(disabled.find("compression: none"), std::string::npos);
  EXPECT_NE(disabled.find("root: '"), std::string::npos);
  EXPECT_NE(disabled.find("- id: liuguang-assistant-prompt\n  config:\n    enabled: false"),
            std::string::npos);

  ASSERT_TRUE(set_assistant_prompt_enabled(paths, true).ok);
  const std::string enabled = ft::test::read_text(patch_path);
  EXPECT_NE(enabled.find("user-custom-row"), std::string::npos);
  EXPECT_NE(enabled.find("- id: liuguang-assistant-prompt\n  config:\n    enabled: true"),
            std::string::npos);
  EXPECT_EQ(enabled.find("enabled: false"), std::string::npos);
}

TEST(AiProfile, MissingPromptBundleFallsBackAndEnsureProfileReinstallsIt) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);
  std::error_code error;
  std::filesystem::remove_all(paths.profile_dir() / "node_modules" /
                                  "liuguang-dsh-assistant-prompt",
                              error);
  ASSERT_FALSE(error);
  EXPECT_FALSE(assistant_prompt_bundle_installed(paths));
  EXPECT_FALSE(assistant_prompt_active(paths, true));
  EXPECT_FALSE(assistant_prompt_active(paths, false));

  // Request generation still works without the prompt bundle and uses the
  // built-in persona prefix.
  Settings settings;
  settings.api_source = ApiSource::Byok;
  settings.model = "mock-model";
  settings.base_url = "http://127.0.0.1:18080/v1";
  const std::string fallback = build_model_overlay(settings, assistant_prompt_active(paths, true));
  EXPECT_NE(fallback.find("你是流光（Liuguang）的刷机助手"), std::string::npos);

  ASSERT_TRUE(ensure_profile(paths).ok);
  EXPECT_TRUE(assistant_prompt_bundle_installed(paths));
}

TEST(AiDsh, CommandKeepsTaskOnStandardInputAndNeverPassesKeyInArgv) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ft::test::create_fake_runtime(paths.runtime_dir());
  EXPECT_TRUE(paths.runtime_ready());

  const std::vector<std::string> argv =
      build_dsh_argv(paths, true, "session-123");
  ASSERT_GE(argv.size(), 10U);
  EXPECT_EQ(argv[0], ft::platform::path_to_utf8(paths.runtime_node()));
  EXPECT_EQ(argv[1], ft::platform::path_to_utf8(paths.runtime_dsh_bin()));
  EXPECT_TRUE(contains(argv, "--profile"));
  EXPECT_TRUE(contains(argv, "liuguang"));
  EXPECT_TRUE(contains(argv, "--patch"));
  EXPECT_TRUE(contains(argv, "--json"));
  EXPECT_TRUE(contains(argv, "--approval-policy"));
  EXPECT_TRUE(contains(argv, "never"));
  EXPECT_TRUE(contains(argv, "--session-id"));
  EXPECT_TRUE(contains(argv, "session-123"));
  for (const std::string& arg : argv) {
    EXPECT_EQ(arg.find("LIUGUANG_AI_API_KEY"), std::string::npos);
    EXPECT_EQ(arg.find("secret-api-key"), std::string::npos);
  }

  const std::vector<std::string> fresh = build_dsh_argv(paths, false, "session-123");
  EXPECT_FALSE(contains(fresh, "--session-id"));
}

TEST(AiDsh, EnvironmentIsolatedAndContainsBridgeAndKey) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  const DshEnvironment environment =
      build_dsh_environment(paths, "http://127.0.0.1:1234", "bridge-token", "secret-api-key");
  const auto value_of = [&environment](const std::string& name) -> std::string {
    for (const auto& [key, value] : environment.set) {
      if (key == name) {
        return value;
      }
    }
    return {};
  };
  EXPECT_EQ(value_of("DSH_HOME"), ft::platform::path_to_utf8(paths.dsh_home()));
  EXPECT_EQ(value_of(kApiKeyEnv), "secret-api-key");
  EXPECT_EQ(value_of(kBridgeUrlEnv), "http://127.0.0.1:1234");
  EXPECT_EQ(value_of(kBridgeTokenEnv), "bridge-token");
  EXPECT_NE(std::find(environment.unset.begin(), environment.unset.end(), "DSH_PROFILE"),
            environment.unset.end());
  EXPECT_NE(std::find(environment.unset.begin(), environment.unset.end(), "OPENAI_API_KEY"),
            environment.unset.end());
}

TEST(AiDsh, ToolWhitelistContainsReadAndActionToolsOnly) {
  const std::vector<std::string_view> allowed = allowed_tools();
  ASSERT_EQ(allowed.size(), 7U);
  EXPECT_TRUE(is_allowed_tool("liuguang_device_state"));
  EXPECT_TRUE(is_allowed_tool("liuguang_parse_package"));
  EXPECT_TRUE(is_allowed_tool("liuguang_recent_logs"));
  EXPECT_TRUE(is_allowed_tool("liuguang_flash"));
  EXPECT_TRUE(is_allowed_tool("liuguang_erase"));
  EXPECT_TRUE(is_allowed_tool("liuguang_backup"));
  EXPECT_TRUE(is_allowed_tool("liuguang_reboot"));
  EXPECT_TRUE(is_action_tool("liuguang_flash"));
  EXPECT_TRUE(is_action_tool("liuguang_erase"));
  EXPECT_TRUE(is_action_tool("liuguang_backup"));
  EXPECT_TRUE(is_action_tool("liuguang_reboot"));
  EXPECT_FALSE(is_action_tool("liuguang_device_state"));
  EXPECT_FALSE(is_action_tool("liuguang_parse_package"));
  EXPECT_FALSE(is_allowed_tool("liuguang_shell"));
  EXPECT_FALSE(is_allowed_tool("bash"));
  EXPECT_FALSE(is_allowed_tool("write"));
  EXPECT_FALSE(is_allowed_tool("plugin_manager"));
  EXPECT_TRUE(constant_time_equals("token", "token"));
  EXPECT_FALSE(constant_time_equals("token", "tokeN"));
  EXPECT_FALSE(constant_time_equals("token", "token "));
}

TEST(AiPaths, RuntimeMustLiveInOwnDataDirectory) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  EXPECT_FALSE(paths.runtime_ready());
  EXPECT_TRUE(contains_text(paths.runtime_problem(), "prepare-ai-runtime"));
  EXPECT_NE(paths.runtime_problem().find("AI 运行时"), std::string::npos);
  EXPECT_EQ(paths.runtime_problem().find("DSH"), std::string::npos);
  ft::test::create_fake_runtime(paths.runtime_dir());
  EXPECT_TRUE(paths.runtime_ready());
  EXPECT_TRUE(paths.runtime_problem().empty());
}

TEST(AiPaths, UsesBundledRuntimeWhenDataDirectoryHasNone) {
  ft::test::TempDir data;
  ft::test::TempDir bundle;
  ft::test::create_fake_runtime(bundle.path / "dsh-runtime");

  Paths paths = Paths::for_data_dir(data.path);
  EXPECT_FALSE(paths.runtime_ready());
  paths.bundled_ai_dir = bundle.path;
  EXPECT_TRUE(paths.runtime_ready());
  EXPECT_EQ(paths.runtime_dir(), bundle.path / "dsh-runtime");
  EXPECT_EQ(paths.runtime_node(),
            bundle.path / "dsh-runtime" / ("node" + ft::platform::executable_suffix()));
  EXPECT_EQ(paths.runtime_dsh_bin(),
            bundle.path / "dsh-runtime" / "dsh" / "lib" / "bin.js");

  // A prepared runtime in the user's own data directory still wins.
  ft::test::create_fake_runtime(paths.ai_dir() / "dsh-runtime");
  EXPECT_EQ(paths.runtime_dir(), paths.ai_dir() / "dsh-runtime");
}

TEST(AiPaths, SeedsBundledHomeOnlyWhenMissing) {
  ft::test::TempDir data;
  ft::test::TempDir bundle;
  ft::test::write_text(bundle.path / "dsh-home" / "profiles" / "liuguang" / "package.json",
                       "{}\n");
  ft::test::write_text(
      bundle.path / "dsh-home" / "profiles" / "liuguang" / "node_modules" /
          "liuguang-dsh-assistant-prompt" / "package.json",
      "{\"name\":\"liuguang-dsh-assistant-prompt\"}\n");

  Paths paths = Paths::for_data_dir(data.path);
  paths.bundled_ai_dir = bundle.path;
  EXPECT_FALSE(std::filesystem::exists(paths.dsh_home()));
  seed_bundled_home(paths);
  EXPECT_EQ(ft::test::read_text(paths.profile_dir() / "package.json"), "{}\n");
  EXPECT_TRUE(std::filesystem::is_regular_file(
      paths.profile_dir() / "node_modules" / "liuguang-dsh-assistant-prompt" /
      "package.json"));

  ft::test::write_text(paths.profile_dir() / "package.json", "{\"user\":true}\n");
  seed_bundled_home(paths);
  EXPECT_EQ(ft::test::read_text(paths.profile_dir() / "package.json"),
            "{\"user\":true}\n");
}
