#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ai/ai_paths.h"

namespace ft::ai {

enum class ApiSource {
  Byok,
  OfficialQuota,
};

// How much local file/command access the assistant runtime gets. The default
// is deliberately the narrowest level; switching to Full is confirmed by the
// GUI and gets a red warning there.
enum class AccessLevel {
  Standard,
  Extended,
  Full,
};

// Non-secret BYOK settings. The API key is stored in a separate, owner-only
// file and never in this document.
struct Settings {
  bool enabled = false;
  std::string base_url;
  std::string model;
  // The official quota API is the default source. BYOK remains available as
  // the second source and owns base_url/api-key.txt.
  ApiSource api_source = ApiSource::OfficialQuota;
  // The bundled DSH prompt plugin is on by default. When it is unavailable
  // or turned off, Liuguang supplies its built-in prompt instead.
  bool prompt_plugin_enabled = true;
  // Standard: Liuguang tools only, user-selected/attached files.
  // Extended: Liuguang tools may read arbitrary local files, no shell.
  // Full: DSH file/shell tools are enabled with danger-full-access.
  AccessLevel access_level = AccessLevel::Standard;
};

struct SettingsLoadResult {
  bool ok = true;
  std::string error;
  Settings settings;
  bool has_api_key = false;
};

struct SettingsSaveResult {
  bool ok = true;
  std::string error;
  bool has_api_key = false;
};

[[nodiscard]] SettingsLoadResult load_settings(const Paths& paths);
[[nodiscard]] std::string read_api_key(const Paths& paths);
// The device token used by the official quota source (ai/device-token).
[[nodiscard]] std::string read_official_token(const Paths& paths);
// api_key == nullopt keeps the existing key, an empty value deletes it and a
// non-empty value replaces it.
[[nodiscard]] SettingsSaveResult save_settings(const Paths& paths, const Settings& settings,
                                               const std::optional<std::string>& api_key);
// Persists only the source selection. BYOK fields and the API key stay
// untouched so the user can switch back without re-entering them.
[[nodiscard]] SettingsSaveResult set_api_source(const Paths& paths, ApiSource source);
// Persists only the prompt-plugin switch. Other settings (including an
// incomplete BYOK form) are left untouched.
[[nodiscard]] SettingsSaveResult set_prompt_plugin_enabled(const Paths& paths, bool enabled);
// Persists only the file access level. The GUI reloads the AI session after
// this succeeds; the host always keeps Liuguang write actions behind their
// own confirmation dialogs, regardless of the level.
[[nodiscard]] SettingsSaveResult set_access_level(const Paths& paths, AccessLevel level);

// Effective provider endpoint and credentials for the active source.
[[nodiscard]] std::string provider_base_url(const Settings& settings);
[[nodiscard]] std::string read_provider_api_key(const Paths& paths,
                                                const Settings& settings);
[[nodiscard]] bool has_provider_api_key(const Paths& paths, const Settings& settings);

[[nodiscard]] std::string_view api_source_token(ApiSource source);
[[nodiscard]] std::optional<ApiSource> api_source_from_token(std::string_view token);
[[nodiscard]] std::string_view access_level_token(AccessLevel level);
[[nodiscard]] std::optional<AccessLevel> access_level_from_token(std::string_view token);
[[nodiscard]] std::string access_level_label(AccessLevel level);
// The official source requires the bundled prompt plugin. The UI greys the
// switch out; this helper is the enforcement used by persistence and runtime.
[[nodiscard]] bool effective_prompt_plugin_enabled(const Settings& settings);
[[nodiscard]] bool prompt_plugin_forced(const Settings& settings);

// Returns an actionable message when these settings cannot start an assistant.
[[nodiscard]] std::optional<std::string> validate_settings(const Settings& settings,
                                                           bool has_api_key);
// Saving validates the required provider fields even while the assistant is
// disabled, so a half-configured form cannot be stored as if it were usable.
[[nodiscard]] std::optional<std::string> validate_settings_for_save(const Settings& settings,
                                                                    bool has_api_key);

// Replace every occurrence of the supplied secrets with "***".
[[nodiscard]] std::string redact_secrets(std::string_view input,
                                         const std::vector<std::string_view>& secrets);

}  // namespace ft::ai
