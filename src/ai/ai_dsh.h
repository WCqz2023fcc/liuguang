#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ai/ai_paths.h"
#include "ai/ai_profile.h"
#include "ai/ai_settings.h"

namespace ft::ai {

inline constexpr const char* kApiKeyEnv = "LIUGUANG_AI_API_KEY";
inline constexpr const char* kBridgeUrlEnv = "LIUGUANG_AI_BRIDGE_URL";
inline constexpr const char* kBridgeTokenEnv = "LIUGUANG_AI_BRIDGE_TOKEN";
inline constexpr const char* kBridgeTokenHeader = "x-liuguang-token";
inline constexpr const char* kProviderId = "liuguang";

struct DshEnvironment {
  std::vector<std::pair<std::string, std::string>> set;
  std::vector<std::string> unset;
};

[[nodiscard]] std::string build_model_overlay(const Settings& settings,
                                              bool assistant_prompt_active = false,
                                              const std::filesystem::path& workspace_root = {});
[[nodiscard]] ProfileResult write_model_overlay(const Paths& paths, const Settings& settings,
                                                bool assistant_prompt_active = false);

// Launcher flags precede app arguments (`--json`, `--approval-policy`,
// `--session-id`). The task itself is written to stdin by the caller.
[[nodiscard]] std::vector<std::string> build_dsh_argv(const Paths& paths, bool resume,
                                                     std::string_view session_id,
                                                     AccessLevel access_level = AccessLevel::Standard);
[[nodiscard]] DshEnvironment build_dsh_environment(const Paths& paths,
                                                   std::string_view bridge_url,
                                                   std::string_view bridge_token,
                                                   std::string_view api_key,
                                                   AccessLevel access_level = AccessLevel::Standard);

[[nodiscard]] bool is_allowed_tool(std::string_view name);
[[nodiscard]] bool is_action_tool(std::string_view name);
[[nodiscard]] std::vector<std::string_view> allowed_tools();
[[nodiscard]] bool constant_time_equals(std::string_view left, std::string_view right);

}  // namespace ft::ai
