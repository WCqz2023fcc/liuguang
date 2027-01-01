#include "ai/ai_dsh.h"

#include <filesystem>
#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "ai/ai_models.h"
#include "ai/ai_official.h"
#include "platform/host.h"

namespace ft::ai {

std::string build_model_overlay(const Settings& settings, bool assistant_prompt_active,
                                const std::filesystem::path& workspace_root) {
  nlohmann::json provider = nlohmann::json::object();
  const bool official = settings.api_source == ApiSource::OfficialQuota;
  provider["displayName"] = official ? "流光限额 API（官方）" : "流光 BYOK";
  provider["apiKeyEnv"] = kApiKeyEnv;
  provider["api"] = "openai-completions";
  provider["baseURL"] =
      official ? official_base_url() : effective_base_url(settings.base_url);
  if (official) {
    // The official service reports exhausted quota as HTTP 429. DSH's default
    // provider retry policy retries rate-limit/server failures five times; the
    // host must surface the backend reason and let the user decide instead.
    nlohmann::json retry = nlohmann::json::object();
    retry["mode"] = "normal";
    retry["maxRetries"] = 0;
    provider["retryPolicy"] = std::move(retry);
  }
  provider["models"] = nlohmann::json::array({{{"id", settings.model}, {"name", settings.model}}});

  nlohmann::json llm = nlohmann::json::object();
  llm["id"] = "llm-pi-ai";
  llm["config"] = nlohmann::json::object();
  llm["config"]["providers"] = nlohmann::json::object();
  llm["config"]["providers"][kProviderId] = provider;

  nlohmann::json default_model = nlohmann::json::object();
  default_model["id"] = "agent-default-model";
  default_model["config"] = nlohmann::json::object();
  default_model["config"]["provider"] = kProviderId;
  default_model["config"]["model"] = settings.model;

  // The prompt plugin is the single role-prompt source when it is active.
  // Otherwise Liuguang supplies the same instructions through personaPrefix.
  // The tools bundle never contributes a role prompt of its own.
  nlohmann::json system_prompt = nlohmann::json::object();
  system_prompt["id"] = "system-prompt";
  system_prompt["config"] = nlohmann::json::object();
  system_prompt["config"]["includeHarnessIdentity"] = false;
  system_prompt["config"]["includeRuntimeContext"] = false;
  system_prompt["config"]["personaPrefix"] =
      assistant_prompt_active
          ? (settings.access_level == AccessLevel::Full
                 ? std::string(
                       "当前文件访问权限为完全权限：除流光工具外，本地文件读写与命令执行工具也"
                       "已启用。仅在用户明确要求时使用这些工具，且不得用命令绕过流光写操作"
                       "的确认弹窗。")
                 : std::string())
          : builtin_system_prompt(settings.access_level);

  nlohmann::json patch = nlohmann::json::array();
  patch.push_back(std::move(llm));
  patch.push_back(std::move(default_model));
  patch.push_back(std::move(system_prompt));
  if (settings.access_level == AccessLevel::Full) {
    // Turning these rows back on re-enables the runtime's own file and shell
    // tools. Id-targeted rows must replace the whole config object, so the
    // sandbox row carries both mode and workspace root.
    std::filesystem::path root = workspace_root;
    if (root.empty()) {
      root = std::filesystem::current_path();
    }
    nlohmann::json sandbox = nlohmann::json::object();
    sandbox["id"] = "sandbox-policy";
    sandbox["config"] = nlohmann::json::object();
    sandbox["config"]["mode"] = "danger-full-access";
    sandbox["config"]["workspaceRoot"] = platform::path_to_utf8(root.lexically_normal());
    sandbox["config"]["additionalWritableRoots"] = nlohmann::json::array();
    patch.push_back(std::move(sandbox));
    // Keep the composed sandbox/approval defaults matching the
    // danger-full-access preset. The permission service derives its default
    // preset from these two values and refuses to activate on a custom mix.
    nlohmann::json approval = nlohmann::json::object();
    approval["id"] = "approval";
    approval["config"] = nlohmann::json::object();
    approval["config"]["policy"] = "never";
    patch.push_back(std::move(approval));

    patch.push_back(nlohmann::json{{"id", "tool-fs"}, {"disabled", false}});
    patch.push_back(nlohmann::json{{"id", "tool-fs-search"}, {"disabled", false}});
#ifdef _WIN32
    patch.push_back(nlohmann::json{{"id", "tool-pwsh"}, {"disabled", false}});
#else
    patch.push_back(nlohmann::json{{"id", "tool-bash"}, {"disabled", false}});
#endif
  }
  return patch.dump(2) + "\n";
}

ProfileResult write_model_overlay(const Paths& paths, const Settings& settings,
                                  bool assistant_prompt_active) {
  ProfileResult result;
  const std::filesystem::path file = paths.overlay_file();
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 运行目录：" + ec.message();
    return result;
  }
  std::ofstream stream(file, std::ios::binary | std::ios::trunc);
  if (!stream) {
    result.ok = false;
    result.error = "无法写入模型配置 " + file.string();
    return result;
  }
  const std::string content =
      build_model_overlay(settings, assistant_prompt_active, paths.workspace_dir());
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
  if (!stream) {
    result.ok = false;
    result.error = "写入模型配置失败";
  }
  return result;
}

std::vector<std::string> build_dsh_argv(const Paths& paths, bool resume,
                                        std::string_view session_id,
                                        AccessLevel access_level) {
  std::vector<std::string> argv;
  argv.push_back(platform::path_to_utf8(paths.runtime_node()));
  argv.push_back(platform::path_to_utf8(paths.runtime_dsh_bin()));
  argv.push_back("--profile");
  argv.push_back("liuguang");
  argv.push_back("--patch");
  argv.push_back(platform::path_to_utf8(paths.overlay_file()));
  argv.push_back("--json");
  argv.push_back("--permission-mode");
  argv.push_back(access_level == AccessLevel::Full ? "danger-full-access"
                                                    : "workspace-write");
  argv.push_back("--approval-policy");
  argv.push_back("never");
  if (resume && !session_id.empty()) {
    argv.push_back("--session-id");
    argv.push_back(std::string(session_id));
  }
  return argv;
}

DshEnvironment build_dsh_environment(const Paths& paths, std::string_view bridge_url,
                                     std::string_view bridge_token, std::string_view api_key,
                                     AccessLevel access_level) {
  DshEnvironment environment;
  environment.set = {
      {"DSH_HOME", platform::path_to_utf8(paths.dsh_home())},
      {kApiKeyEnv, std::string(api_key)},
      {kBridgeUrlEnv, std::string(bridge_url)},
      {kBridgeTokenEnv, std::string(bridge_token)},
      {"LIUGUANG_AI_ACCESS_LEVEL", std::string(access_level_token(access_level))},
  };
  // The child must not accidentally use the invoking user's DSH profile,
  // installation, or ambient provider credentials. Its own DSH_HOME and
  // Liuguang API key are set above.
  environment.unset = {
      "DSH_PROFILE", "DSH_PROFILE_DIR", "DSH_INSTALL_DIR", "DSH_NODE_EXECUTABLE",
      "DSH_CONTEXT_WINDOW", "DSH_MAX_TOKENS_AS_SUCCESS",
      "DEEPSEEK_API_KEY", "OPENAI_API_KEY", "ANTHROPIC_API_KEY", "GEMINI_API_KEY",
      "GOOGLE_API_KEY", "OPENROUTER_API_KEY", "MOONSHOT_API_KEY", "ZAI_API_KEY",
      "XAI_API_KEY",
  };
  return environment;
}

bool is_allowed_tool(std::string_view name) {
  for (const std::string_view allowed : allowed_tools()) {
    if (allowed == name) {
      return true;
    }
  }
  return false;
}

std::vector<std::string_view> allowed_tools() {
  return {
      "liuguang_device_state",
      "liuguang_parse_package",
      "liuguang_recent_logs",
      "liuguang_backup",
      "liuguang_flash",
      "liuguang_erase",
      "liuguang_reboot",
  };
}

bool is_action_tool(std::string_view name) {
  return name == "liuguang_backup" || name == "liuguang_flash" ||
         name == "liuguang_erase" || name == "liuguang_reboot";
}

bool constant_time_equals(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) {
    return false;
  }
  unsigned char difference = 0;
  for (std::size_t index = 0; index < left.size(); ++index) {
    difference = static_cast<unsigned char>(
        difference |
        (static_cast<unsigned char>(left[index]) ^ static_cast<unsigned char>(right[index])));
  }
  return difference == 0;
}

}  // namespace ft::ai
