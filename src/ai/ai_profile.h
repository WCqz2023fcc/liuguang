#pragma once

#include <filesystem>
#include <string>

#include "ai/ai_paths.h"
#include "ai/ai_settings.h"

namespace ft::ai {

struct ProfileResult {
  bool ok = true;
  std::string error;
  // Non-fatal messages, for example when the bundled prompt plugin source is
  // missing and Liuguang will fall back to its built-in prompt.
  std::string warning;
};

// Create or repair Liuguang's own DSH profile under the application data
// directory. The tool bundle is application-owned; optional later plugin
// packages stay in the profile's bundle list.
[[nodiscard]] ProfileResult ensure_profile(const Paths& paths);

[[nodiscard]] std::string tool_plugin_source();
[[nodiscard]] std::string bundle_patch_source();
[[nodiscard]] std::string builtin_system_prompt();
[[nodiscard]] std::string builtin_system_prompt(AccessLevel access_level);

// The optional assistant prompt bundle lives in the profile's node_modules.
// The profile's cordis.patch.yml owns the user-visible on/off switch.
[[nodiscard]] bool assistant_prompt_bundle_installed(const Paths& paths);
[[nodiscard]] bool assistant_prompt_switch_enabled(const Paths& paths);
[[nodiscard]] bool assistant_prompt_active(const Paths& paths, bool setting_enabled);
[[nodiscard]] ProfileResult set_assistant_prompt_enabled(const Paths& paths, bool enabled);
[[nodiscard]] std::filesystem::path assistant_prompt_bundle_source();

}  // namespace ft::ai
