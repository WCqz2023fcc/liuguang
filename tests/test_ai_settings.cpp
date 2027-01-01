#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "ai/ai_paths.h"
#include "ai/ai_models.h"
#include "ai/ai_official.h"
#include "ai/ai_settings.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

ft::ai::Paths test_paths(const ft::test::TempDir& dir) {
  return ft::ai::Paths::for_data_dir(dir.path);
}

}  // namespace

TEST(AiSettings, DefaultsAreDisabledAndHaveNoApiKey) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  const SettingsLoadResult loaded = load_settings(paths);
  EXPECT_TRUE(loaded.ok);
  EXPECT_FALSE(loaded.settings.enabled);
  EXPECT_TRUE(loaded.settings.base_url.empty());
  EXPECT_TRUE(loaded.settings.model.empty());
  EXPECT_EQ(loaded.settings.api_source, ApiSource::OfficialQuota);
  EXPECT_TRUE(loaded.settings.prompt_plugin_enabled);
  EXPECT_FALSE(loaded.has_api_key);
  EXPECT_TRUE(read_official_token(paths).empty());
  EXPECT_TRUE(read_api_key(paths).empty());
}

TEST(AiSettings, KeyIsStoredOutsideSettingsDocument) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.base_url = "https://api.example.com/v1";
  settings.model = "mock-model";
  const auto saved = save_settings(paths, settings, "super-secret-key");
  ASSERT_TRUE(saved.ok) << saved.error;
  EXPECT_TRUE(saved.has_api_key);
  EXPECT_EQ(read_api_key(paths), "super-secret-key");

  const std::string settings_text = ft::test::read_text(paths.settings_file());
  EXPECT_EQ(settings_text.find("super-secret-key"), std::string::npos);
  EXPECT_NE(settings_text.find("mock-model"), std::string::npos);
  EXPECT_NE(settings_text.find("https://api.example.com/v1"), std::string::npos);

#ifndef _WIN32
  const auto permissions = std::filesystem::status(paths.api_key_file()).permissions();
  EXPECT_TRUE((permissions & std::filesystem::perms::group_all) ==
              std::filesystem::perms::none);
  EXPECT_TRUE((permissions & std::filesystem::perms::others_all) ==
              std::filesystem::perms::none);
#endif

  const SettingsLoadResult loaded = load_settings(paths);
  EXPECT_TRUE(loaded.ok);
  EXPECT_TRUE(loaded.settings.enabled);
  EXPECT_EQ(loaded.settings.base_url, "https://api.example.com/v1");
  EXPECT_EQ(loaded.settings.model, "mock-model");
  EXPECT_EQ(loaded.settings.api_source, ApiSource::Byok);
  EXPECT_TRUE(loaded.settings.prompt_plugin_enabled);
  EXPECT_TRUE(loaded.has_api_key);
  EXPECT_NE(ft::test::read_text(paths.settings_file()).find("\"api_source\": \"byok\""),
            std::string::npos);
}

TEST(AiSettings, PromptSwitchCanBePersistedWithoutAByokConfiguration) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  ft::test::write_text(
      paths.settings_file(),
      R"({"version":1,"enabled":true,"base_url":"","model":"","api_source":"byok"})");
  const auto saved = set_prompt_plugin_enabled(paths, false);
  ASSERT_TRUE(saved.ok) << saved.error;
  const SettingsLoadResult loaded = load_settings(paths);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_FALSE(loaded.settings.prompt_plugin_enabled);
  EXPECT_TRUE(loaded.settings.enabled);
  EXPECT_TRUE(loaded.settings.base_url.empty());
  EXPECT_TRUE(read_api_key(paths).empty());
}

TEST(AiSettings, EmptyNewKeyKeepsExistingKey) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.base_url = "https://api.example.com/v1";
  settings.model = "mock-model";
  ASSERT_TRUE(save_settings(paths, settings, "stored-key").ok);
  const auto saved = save_settings(paths, settings, std::nullopt);
  ASSERT_TRUE(saved.ok) << saved.error;
  EXPECT_EQ(read_api_key(paths), "stored-key");
}

TEST(AiSettings, ValidationRequiresFieldsAndKeyWhenEnabled) {
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.model = "mock-model";
  EXPECT_TRUE(validate_settings(settings, false).has_value());
  // An empty Base URL resolves to the default DeepSeek endpoint.
  EXPECT_FALSE(validate_settings(settings, true).has_value());
  settings.base_url = "https://api.example.com/v1";
  EXPECT_FALSE(validate_settings(settings, true).has_value());

  settings.base_url = "ftp://example.com";
  EXPECT_TRUE(validate_settings(settings, true).has_value());
  settings.base_url = "https://example.com/v1";
  settings.model = "";
  EXPECT_TRUE(validate_settings(settings, true).has_value());

  settings.enabled = false;
  EXPECT_FALSE(validate_settings(settings, false).has_value());
}

TEST(AiSettings, SaveRequiresApiKeyAndModelEvenWhenAssistantIsDisabled) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = false;
  settings.api_source = ApiSource::Byok;
  EXPECT_TRUE(validate_settings_for_save(settings, false).has_value());
  const SettingsSaveResult missing_key = save_settings(paths, settings, std::nullopt);
  EXPECT_FALSE(missing_key.ok);
  EXPECT_FALSE(std::filesystem::exists(paths.settings_file()));

  settings.model = "mock-model";
  EXPECT_TRUE(validate_settings_for_save(settings, false).has_value());
  EXPECT_FALSE(validate_settings_for_save(settings, true).has_value());
  Settings missing_model = settings;
  missing_model.model.clear();
  EXPECT_TRUE(validate_settings_for_save(missing_model, true).has_value());
  const SettingsSaveResult saved_without_model = save_settings(paths, missing_model, "key");
  EXPECT_FALSE(saved_without_model.ok);
  EXPECT_FALSE(std::filesystem::exists(paths.settings_file()));
  const SettingsSaveResult saved = save_settings(paths, settings, "key");
  EXPECT_TRUE(saved.ok);
  EXPECT_TRUE(std::filesystem::exists(paths.settings_file()));
  EXPECT_NE(ft::test::read_text(paths.settings_file()).find("\"base_url\": \"\""),
            std::string::npos);
}

TEST(AiSettings, OfficialSourceForcesPromptPluginOnAndCanBeSaved) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  ft::test::write_text(
      paths.settings_file(),
      R"({"version":1,"enabled":false,"base_url":"","model":"mock-model","api_source":"official_quota","prompt_plugin_enabled":false})");
  const SettingsLoadResult loaded = load_settings(paths);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_EQ(loaded.settings.api_source, ApiSource::OfficialQuota);
  EXPECT_TRUE(loaded.settings.prompt_plugin_enabled);
  EXPECT_TRUE(prompt_plugin_forced(loaded.settings));
  EXPECT_TRUE(effective_prompt_plugin_enabled(loaded.settings));

  const SettingsSaveResult switched = set_prompt_plugin_enabled(paths, false);
  ASSERT_TRUE(switched.ok) << switched.error;
  const SettingsLoadResult reloaded = load_settings(paths);
  ASSERT_TRUE(reloaded.ok) << reloaded.error;
  EXPECT_TRUE(reloaded.settings.prompt_plugin_enabled);
  EXPECT_NE(ft::test::read_text(paths.settings_file()).find("\"api_source\": \"official_quota\""),
            std::string::npos);
  EXPECT_FALSE(validate_settings_for_save(reloaded.settings, false).has_value());
  EXPECT_FALSE(validate_settings(reloaded.settings, false).has_value());
  const SettingsSaveResult saved_official =
      save_settings(paths, reloaded.settings, std::nullopt);
  EXPECT_TRUE(saved_official.ok) << saved_official.error;
  EXPECT_TRUE(
      ft::test::read_text(paths.settings_file()).find("official_quota") != std::string::npos);
}

TEST(AiSettings, ByokSourceCanTurnPromptPluginOff) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.model = "mock-model";
  settings.api_source = ApiSource::Byok;
  ASSERT_TRUE(save_settings(paths, settings, "key").ok);
  ASSERT_TRUE(set_prompt_plugin_enabled(paths, false).ok);
  const SettingsLoadResult loaded = load_settings(paths);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_FALSE(loaded.settings.prompt_plugin_enabled);
  EXPECT_FALSE(prompt_plugin_forced(loaded.settings));
  EXPECT_FALSE(effective_prompt_plugin_enabled(loaded.settings));
}

TEST(AiSettings, InvalidKeyNewlinesAreRejectedWithoutWritingKey) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = false;
  const auto saved = save_settings(paths, settings, "key\ninjected");
  EXPECT_FALSE(saved.ok);
  EXPECT_FALSE(std::filesystem::exists(paths.api_key_file()));
}

TEST(AiSettings, MalformedSettingsFileIsReported) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  ft::test::write_text(paths.settings_file(), "{not json");
  const SettingsLoadResult loaded = load_settings(paths);
  EXPECT_FALSE(loaded.ok);
  EXPECT_FALSE(loaded.error.empty());
}

TEST(AiSettings, RedactionReplacesEverySecret) {
  const std::string text = "url=https://example.com key=abc123 token=token456";
  const std::vector<std::string_view> secrets = {"abc123", "token456"};
  const std::string redacted = redact_secrets(text, secrets);
  EXPECT_EQ(redacted.find("abc123"), std::string::npos);
  EXPECT_EQ(redacted.find("token456"), std::string::npos);
  EXPECT_NE(redacted.find("***"), std::string::npos);
}

TEST(AiSettings, OfficialValidationOnlyRequiresModelAndUsesDeviceToken) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = true;
  EXPECT_EQ(settings.api_source, ApiSource::OfficialQuota);
  EXPECT_TRUE(validate_settings(settings, false).has_value());
  settings.model = "deepseek-flash";
  settings.base_url = "not a url";
  EXPECT_FALSE(validate_settings(settings, false).has_value());
  EXPECT_FALSE(validate_settings_for_save(settings, false).has_value());
  EXPECT_EQ(provider_base_url(settings), official_base_url());
  EXPECT_FALSE(has_provider_api_key(paths, settings));
  ASSERT_TRUE(write_device_token(paths, "lgd_test_token").ok);
  EXPECT_EQ(read_provider_api_key(paths, settings), "lgd_test_token");
  EXPECT_TRUE(has_provider_api_key(paths, settings));
  EXPECT_EQ(read_official_token(paths), "lgd_test_token");
}

TEST(AiSettings, SwitchingSourcesPreservesByokFieldsAndForcesPrompt) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  Settings settings;
  settings.enabled = true;
  settings.api_source = ApiSource::Byok;
  settings.base_url = "https://api.example.com/v1";
  settings.model = "mock-model";
  ASSERT_TRUE(save_settings(paths, settings, "byok-key").ok);
  ASSERT_TRUE(set_prompt_plugin_enabled(paths, false).ok);

  const SettingsSaveResult official = set_api_source(paths, ApiSource::OfficialQuota);
  ASSERT_TRUE(official.ok) << official.error;
  const SettingsLoadResult official_loaded = load_settings(paths);
  ASSERT_TRUE(official_loaded.ok) << official_loaded.error;
  EXPECT_EQ(official_loaded.settings.api_source, ApiSource::OfficialQuota);
  EXPECT_EQ(official_loaded.settings.base_url, "https://api.example.com/v1");
  EXPECT_EQ(official_loaded.settings.model, "mock-model");
  EXPECT_TRUE(official_loaded.settings.prompt_plugin_enabled);
  EXPECT_TRUE(prompt_plugin_forced(official_loaded.settings));
  EXPECT_EQ(read_api_key(paths), "byok-key");
  EXPECT_EQ(provider_base_url(official_loaded.settings), official_base_url());

  const SettingsSaveResult byok = set_api_source(paths, ApiSource::Byok);
  ASSERT_TRUE(byok.ok) << byok.error;
  const SettingsLoadResult byok_loaded = load_settings(paths);
  ASSERT_TRUE(byok_loaded.ok) << byok_loaded.error;
  EXPECT_EQ(byok_loaded.settings.api_source, ApiSource::Byok);
  EXPECT_EQ(byok_loaded.settings.base_url, "https://api.example.com/v1");
  EXPECT_TRUE(byok_loaded.settings.prompt_plugin_enabled);
  ASSERT_TRUE(set_prompt_plugin_enabled(paths, false).ok);
  const SettingsLoadResult turned_off = load_settings(paths);
  ASSERT_TRUE(turned_off.ok) << turned_off.error;
  EXPECT_FALSE(turned_off.settings.prompt_plugin_enabled);
}
