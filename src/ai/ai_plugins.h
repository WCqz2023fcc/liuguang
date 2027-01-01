#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "ai/ai_paths.h"

namespace ft::ai {

// One DSH plugin/bundle discovered in Liuguang's embedded profile.
struct DshPluginInfo {
  std::string name;         // package name / bundle identifier
  std::string title;        // localized display title, falls back to name
  std::string version;
  std::string description;
  bool enabled = false;
  bool installed = false;
  // Required Liuguang/runtime bundles cannot be disabled.
  bool required = false;
  std::string lock_reason;
  // Non-fatal problem for this entry (missing package, invalid bundle, ...).
  std::string error;
  bool prompt = false;
};

struct DshPluginListResult {
  bool ok = true;
  std::string error;
  std::vector<DshPluginInfo> plugins;
};

struct DshPluginResult {
  bool ok = true;
  std::string error;
  std::string name;
};

[[nodiscard]] bool is_required_dsh_plugin(std::string_view name);
[[nodiscard]] bool is_prompt_dsh_plugin(std::string_view name);

// Lists DSH bundles installed in Liuguang's own profile (profile bundles plus
// local node_modules packages with a dsh.bundle manifest). Runtime-owned
// @deepseek-ai base/headless bundles are not listed as manageable plugins.
[[nodiscard]] DshPluginListResult list_profile_plugins(const Paths& paths);

// Enables/disables a profile plugin. For the assistant prompt bundle this
// also toggles the profile cordis.patch.yml row. Other bundles are selected
// or deselected in dsh.profile.bundles, preserving installed files so a
// disabled plugin can be re-enabled without reinstalling.
[[nodiscard]] DshPluginResult set_dsh_plugin_enabled(const Paths& paths,
                                                     std::string_view name,
                                                     bool enabled);

// Installs an unpacked local plugin directory into the profile's node_modules
// and enables it. Compressed archives are intentionally rejected with a clear
// message because the embedded runtime has no package manager.
[[nodiscard]] DshPluginResult import_dsh_plugin(const Paths& paths,
                                                const std::filesystem::path& source);

}  // namespace ft::ai
