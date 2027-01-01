#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "ai/ai_paths.h"
#include "ai/ai_plugins.h"
#include "ai/ai_profile.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

const DshPluginInfo* find_plugin(const DshPluginListResult& result,
                                 const std::string& name) {
  for (const DshPluginInfo& plugin : result.plugins) {
    if (plugin.name == name) {
      return &plugin;
    }
  }
  return nullptr;
}

void write_fake_plugin(const std::filesystem::path& dir, const std::string& name,
                       const std::string& version = "2.3.4",
                       const std::string& description = "Test plugin") {
  ft::test::write_text(
      dir / "package.json",
      "{\n"
      "  \"name\": \"" + name + "\",\n"
      "  \"version\": \"" + version + "\",\n"
      "  \"description\": \"" + description + "\",\n"
      "  \"type\": \"module\",\n"
      "  \"main\": \"index.js\",\n"
      "  \"dsh\": { \"bundle\": { \"patch\": \"./cordis.patch.yml\" } }\n"
      "}\n");
  ft::test::write_text(dir / "index.js", "export const name = 'test'\n");
  ft::test::write_text(
      dir / "cordis.patch.yml",
      "- insert:\n"
      "    - id: test-plugin\n"
      "      name: " + name + "\n");
  ft::test::write_text(
      dir / "locale" / "zh.json",
      "{\"meta\":{\"title\":\"测试插件\",\"description\":\"来自 locale 的说明\"}}\n");
}

}  // namespace

TEST(AiPlugins, ListsEmbeddedProfilePluginsWithMetadata) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);

  const DshPluginListResult listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  ASSERT_EQ(listed.plugins.size(), 2U);

  const DshPluginInfo* tools = find_plugin(listed, "liuguang-dsh-tools");
  ASSERT_NE(tools, nullptr);
  EXPECT_TRUE(tools->installed);
  EXPECT_TRUE(tools->enabled);
  EXPECT_TRUE(tools->required);
  EXPECT_FALSE(tools->lock_reason.empty());
  EXPECT_EQ(tools->version, "0.1.0");
  EXPECT_FALSE(tools->description.empty());

  const DshPluginInfo* prompt = find_plugin(listed, "liuguang-dsh-assistant-prompt");
  ASSERT_NE(prompt, nullptr);
  EXPECT_TRUE(prompt->installed);
  EXPECT_TRUE(prompt->enabled);
  EXPECT_FALSE(prompt->required);
  EXPECT_TRUE(prompt->prompt);
  EXPECT_EQ(prompt->version, "1.0.0");
  EXPECT_EQ(prompt->title, "流光刷机助手提示词");
  EXPECT_FALSE(prompt->description.empty());
}

TEST(AiPlugins, RejectsDisablingRequiredPlugin) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);
  const DshPluginResult result =
      set_dsh_plugin_enabled(paths, "liuguang-dsh-tools", false);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(result.error.empty());
  const DshPluginListResult listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  const DshPluginInfo* tools = find_plugin(listed, "liuguang-dsh-tools");
  ASSERT_NE(tools, nullptr);
  EXPECT_TRUE(tools->enabled);
}

TEST(AiPlugins, PromptPluginToggleUpdatesProfileSwitch) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);

  ASSERT_TRUE(set_dsh_plugin_enabled(paths, "liuguang-dsh-assistant-prompt", false).ok);
  DshPluginListResult listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  const DshPluginInfo* prompt = find_plugin(listed, "liuguang-dsh-assistant-prompt");
  ASSERT_NE(prompt, nullptr);
  EXPECT_FALSE(prompt->enabled);
  EXPECT_FALSE(assistant_prompt_switch_enabled(paths));

  ASSERT_TRUE(set_dsh_plugin_enabled(paths, "liuguang-dsh-assistant-prompt", true).ok);
  listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  prompt = find_plugin(listed, "liuguang-dsh-assistant-prompt");
  ASSERT_NE(prompt, nullptr);
  EXPECT_TRUE(prompt->enabled);
  EXPECT_TRUE(assistant_prompt_switch_enabled(paths));
}

TEST(AiPlugins, ImportsLocalDirectoryAndCanToggleIt) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);

  const std::filesystem::path source = dir.path / "source-plugin";
  write_fake_plugin(source, "test-dsh-plugin");
  const DshPluginResult imported = import_dsh_plugin(paths, source);
  ASSERT_TRUE(imported.ok) << imported.error;
  EXPECT_EQ(imported.name, "test-dsh-plugin");
  EXPECT_TRUE(std::filesystem::is_regular_file(
      paths.profile_dir() / "node_modules" / "test-dsh-plugin" / "package.json"));

  DshPluginListResult listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  const DshPluginInfo* plugin = find_plugin(listed, "test-dsh-plugin");
  ASSERT_NE(plugin, nullptr);
  EXPECT_TRUE(plugin->installed);
  EXPECT_TRUE(plugin->enabled);
  EXPECT_EQ(plugin->version, "2.3.4");
  EXPECT_EQ(plugin->title, "测试插件");
  EXPECT_EQ(plugin->description, "来自 locale 的说明");

  ASSERT_TRUE(set_dsh_plugin_enabled(paths, "test-dsh-plugin", false).ok);
  listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  plugin = find_plugin(listed, "test-dsh-plugin");
  ASSERT_NE(plugin, nullptr);
  EXPECT_FALSE(plugin->enabled);
  EXPECT_TRUE(plugin->installed);

  ASSERT_TRUE(set_dsh_plugin_enabled(paths, "test-dsh-plugin", true).ok);
  listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  plugin = find_plugin(listed, "test-dsh-plugin");
  ASSERT_NE(plugin, nullptr);
  EXPECT_TRUE(plugin->enabled);
}

TEST(AiPlugins, ImportRejectsArchivesInvalidBundlesAndProtectedNames) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ASSERT_TRUE(ensure_profile(paths).ok);

  const std::filesystem::path archive = dir.path / "plugin.tgz";
  ft::test::write_text(archive, "not a directory");
  DshPluginResult result = import_dsh_plugin(paths, archive);
  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("解压"), std::string::npos);

  const std::filesystem::path missing_patch = dir.path / "missing-patch";
  write_fake_plugin(missing_patch, "missing-patch-plugin");
  std::error_code ec;
  std::filesystem::remove(missing_patch / "cordis.patch.yml", ec);
  result = import_dsh_plugin(paths, missing_patch);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(result.error.empty());

  const std::filesystem::path protected_dir = dir.path / "protected";
  write_fake_plugin(protected_dir, "liuguang-dsh-tools");
  result = import_dsh_plugin(paths, protected_dir);
  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("内置"), std::string::npos);
}

TEST(AiPlugins, CorruptProfileManifestIsReportedWithoutThrowing) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ft::test::write_text(paths.profile_dir() / "package.json", "{not json");
  const DshPluginListResult listed = list_profile_plugins(paths);
  EXPECT_FALSE(listed.ok);
  EXPECT_FALSE(listed.error.empty());
  const DshPluginResult toggled =
      set_dsh_plugin_enabled(paths, "test-dsh-plugin", false);
  EXPECT_FALSE(toggled.ok);
  EXPECT_FALSE(toggled.error.empty());
}

TEST(AiPlugins, MissingProfileListsNothingAndErrorsAreActionable) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  const DshPluginListResult listed = list_profile_plugins(paths);
  ASSERT_TRUE(listed.ok) << listed.error;
  EXPECT_TRUE(listed.plugins.empty());
  const DshPluginResult missing =
      set_dsh_plugin_enabled(paths, "does-not-exist", true);
  EXPECT_FALSE(missing.ok);
  EXPECT_NE(missing.error.find("未找到"), std::string::npos);
}
