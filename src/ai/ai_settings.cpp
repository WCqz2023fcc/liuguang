#include "ai/ai_settings.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "ai/ai_models.h"
#include "ai/ai_official.h"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ft::ai {
namespace {

std::string trim(std::string value) {
  const auto not_space = [](unsigned char c) { return std::isspace(c) == 0; };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
  value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
  return value;
}

bool has_line_break(std::string_view value) {
  return value.find('\n') != std::string_view::npos ||
         value.find('\r') != std::string_view::npos;
}

bool write_text(const std::filesystem::path& path, std::string_view content, bool secret,
                std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    *error = "无法创建 AI 数据目录 " + path.parent_path().string() + "：" + ec.message();
    return false;
  }
#ifdef _WIN32
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream) {
    *error = "无法写入 " + path.string();
    return false;
  }
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
  if (!stream) {
    *error = "写入失败 " + path.string();
    return false;
  }
  (void)secret;
  return true;
#else
  const int fd =
      ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, secret ? 0600 : 0644);
  if (fd < 0) {
    *error = "无法写入 " + path.string();
    return false;
  }
  std::size_t written = 0;
  while (written < content.size()) {
    const ssize_t chunk =
        ::write(fd, content.data() + written, content.size() - written);
    if (chunk <= 0) {
      ::close(fd);
      *error = "写入失败 " + path.string();
      return false;
    }
    written += static_cast<std::size_t>(chunk);
  }
  if (secret) {
    ::fchmod(fd, S_IRUSR | S_IWUSR);
  }
  ::close(fd);
  return true;
#endif
}

bool remove_file_if_present(const std::filesystem::path& path, std::string* error) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
  if (ec) {
    *error = "无法删除 " + path.string() + "：" + ec.message();
    return false;
  }
  return true;
}

bool write_settings_document(const ft::ai::Paths& paths, const Settings& settings,
                             std::string* error) {
  nlohmann::json document = nlohmann::json::object();
  document["version"] = 1;
  document["enabled"] = settings.enabled;
  document["base_url"] = settings.base_url;
  document["model"] = settings.model;
  document["api_source"] = api_source_token(settings.api_source);
  document["prompt_plugin_enabled"] = settings.prompt_plugin_enabled;
  document["access_level"] = access_level_token(settings.access_level);
  return write_text(paths.settings_file(), document.dump(2) + "\n", false, error);
}

std::optional<std::string> validate_provider_fields(const Settings& settings,
                                                    bool has_api_key) {
  if ((settings.api_source == ApiSource::Byok && has_line_break(settings.base_url)) ||
      has_line_break(settings.model) ||
      has_line_break(api_source_token(settings.api_source))) {
    return std::string("Base URL、模型名称和 API 来源不能包含换行");
  }
  // The official source ignores the BYOK Base URL/API key fields; the device
  // token is acquired and persisted by the official client. Only the model is
  // required here, and registration errors are reported asynchronously.
  if (settings.api_source == ApiSource::OfficialQuota) {
    if (settings.model.empty()) {
      return std::string("需要选择或填写模型名称");
    }
    return std::nullopt;
  }
  const std::string base_url = effective_base_url(settings.base_url);
  const std::string lower_url = [&base_url] {
    std::string lower = base_url;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
  }();
  if (lower_url.rfind("http://", 0) != 0 && lower_url.rfind("https://", 0) != 0) {
    return std::string("Base URL 必须以 http:// 或 https:// 开头");
  }
  if (std::any_of(base_url.begin(), base_url.end(),
                  [](unsigned char c) { return std::isspace(c) != 0; })) {
    return std::string("Base URL 不能包含空白字符");
  }
  if (settings.model.empty()) {
    return std::string("需要填写模型名称");
  }
  if (!has_api_key) {
    return std::string("需要填写 API Key");
  }
  return std::nullopt;
}

}  // namespace

SettingsLoadResult load_settings(const Paths& paths) {
  SettingsLoadResult result;
  const std::filesystem::path file = paths.settings_file();
  std::error_code ec;
  if (!std::filesystem::exists(file, ec)) {
    result.has_api_key = !read_api_key(paths).empty();
    return result;
  }
  std::ifstream stream(file, std::ios::binary);
  if (!stream) {
    result.ok = false;
    result.error = "无法读取 AI 设置文件 " + file.string();
    return result;
  }
  std::string content((std::istreambuf_iterator<char>(stream)),
                      std::istreambuf_iterator<char>());
  try {
    const nlohmann::json document = nlohmann::json::parse(content);
    if (!document.is_object()) {
      throw std::runtime_error("设置文件必须是一个 JSON 对象");
    }
    result.settings.enabled = document.value("enabled", false);
    result.settings.base_url = document.value("base_url", std::string());
    result.settings.model = document.value("model", std::string());
    const std::string source_token =
        document.value("api_source", std::string("official_quota"));
    const auto source = api_source_from_token(source_token);
    if (!source.has_value()) {
      result.ok = false;
      result.error = "AI 设置文件包含不支持的 API 来源：" + source_token;
      return result;
    }
    result.settings.api_source = *source;
    result.settings.prompt_plugin_enabled =
        document.value("prompt_plugin_enabled", true);
    if (prompt_plugin_forced(result.settings)) {
      result.settings.prompt_plugin_enabled = true;
    }
    const std::string level_token =
        document.value("access_level", std::string("standard"));
    const auto level = access_level_from_token(level_token);
    if (!level.has_value()) {
      result.ok = false;
      result.error = "AI 设置文件包含不支持的文件访问权限：" + level_token;
      return result;
    }
    result.settings.access_level = *level;
  } catch (const std::exception& error) {
    result.ok = false;
    result.error = "AI 设置文件损坏：" + std::string(error.what());
    return result;
  }
  result.has_api_key = !read_api_key(paths).empty();
  return result;
}

std::string read_api_key(const Paths& paths) {
  std::ifstream stream(paths.api_key_file(), std::ios::binary);
  if (!stream) {
    return {};
  }
  std::string key((std::istreambuf_iterator<char>(stream)),
                  std::istreambuf_iterator<char>());
  return trim(std::move(key));
}

std::string read_official_token(const Paths& paths) {
  return read_device_token(paths);
}

SettingsSaveResult save_settings(const Paths& paths, const Settings& settings,
                                 const std::optional<std::string>& api_key) {
  SettingsSaveResult result;
  std::error_code ec;
  std::filesystem::create_directories(paths.ai_dir(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 数据目录：" + ec.message();
    return result;
  }

  bool has_key = !read_api_key(paths).empty();
  if (api_key.has_value()) {
    const std::string normalized = trim(*api_key);
    if (has_line_break(normalized)) {
      result.ok = false;
      result.error = "API Key 不能包含换行";
      return result;
    }
    has_key = !normalized.empty();
  }
  Settings updated = settings;
  if (prompt_plugin_forced(updated)) {
    updated.prompt_plugin_enabled = true;
  }
  if (const auto problem = validate_settings_for_save(updated, has_key);
      problem.has_value()) {
    result.ok = false;
    result.error = *problem;
    return result;
  }

  if (api_key.has_value()) {
    const std::string normalized = trim(*api_key);
    if (normalized.empty()) {
      if (!remove_file_if_present(paths.api_key_file(), &result.error)) {
        result.ok = false;
        return result;
      }
    } else if (!write_text(paths.api_key_file(), normalized, true, &result.error)) {
      result.ok = false;
      return result;
    }
  }

  if (!write_settings_document(paths, updated, &result.error)) {
    result.ok = false;
    return result;
  }
  result.has_api_key = has_key;
  return result;
}

SettingsSaveResult set_prompt_plugin_enabled(const Paths& paths, bool enabled) {
  SettingsSaveResult result;
  const SettingsLoadResult loaded = load_settings(paths);
  if (!loaded.ok) {
    result.ok = false;
    result.error = loaded.error;
    return result;
  }
  Settings settings = loaded.settings;
  settings.prompt_plugin_enabled = prompt_plugin_forced(settings) ? true : enabled;
  std::error_code ec;
  std::filesystem::create_directories(paths.ai_dir(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 数据目录：" + ec.message();
    return result;
  }
  if (!write_settings_document(paths, settings, &result.error)) {
    result.ok = false;
    return result;
  }
  result.has_api_key = loaded.has_api_key;
  return result;
}

SettingsSaveResult set_api_source(const Paths& paths, ApiSource source) {
  SettingsSaveResult result;
  const SettingsLoadResult loaded = load_settings(paths);
  if (!loaded.ok) {
    result.ok = false;
    result.error = loaded.error;
    return result;
  }
  Settings settings = loaded.settings;
  settings.api_source = source;
  if (prompt_plugin_forced(settings)) {
    settings.prompt_plugin_enabled = true;
  }
  std::error_code ec;
  std::filesystem::create_directories(paths.ai_dir(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 数据目录：" + ec.message();
    return result;
  }
  if (!write_settings_document(paths, settings, &result.error)) {
    result.ok = false;
    return result;
  }
  result.has_api_key = loaded.has_api_key;
  return result;
}

SettingsSaveResult set_access_level(const Paths& paths, AccessLevel level) {
  SettingsSaveResult result;
  const SettingsLoadResult loaded = load_settings(paths);
  if (!loaded.ok) {
    result.ok = false;
    result.error = loaded.error;
    return result;
  }
  Settings settings = loaded.settings;
  settings.access_level = level;
  std::error_code ec;
  std::filesystem::create_directories(paths.ai_dir(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 数据目录：" + ec.message();
    return result;
  }
  if (!write_settings_document(paths, settings, &result.error)) {
    result.ok = false;
    return result;
  }
  result.has_api_key = loaded.has_api_key;
  return result;
}

std::string provider_base_url(const Settings& settings) {
  if (settings.api_source == ApiSource::OfficialQuota) {
    return official_base_url();
  }
  return effective_base_url(settings.base_url);
}

std::string read_provider_api_key(const Paths& paths, const Settings& settings) {
  if (settings.api_source == ApiSource::OfficialQuota) {
    return read_device_token(paths);
  }
  return read_api_key(paths);
}

bool has_provider_api_key(const Paths& paths, const Settings& settings) {
  return !read_provider_api_key(paths, settings).empty();
}

std::optional<std::string> validate_settings(const Settings& settings, bool has_api_key) {
  if ((settings.api_source == ApiSource::Byok && has_line_break(settings.base_url)) ||
      has_line_break(settings.model)) {
    return std::string("Base URL 和模型名称不能包含换行");
  }
  if (!settings.enabled) {
    return std::nullopt;
  }
  return validate_provider_fields(settings, has_api_key);
}

std::optional<std::string> validate_settings_for_save(const Settings& settings,
                                                      bool has_api_key) {
  return validate_provider_fields(settings, has_api_key);
}

std::string_view api_source_token(ApiSource source) {
  switch (source) {
    case ApiSource::Byok:
      return "byok";
    case ApiSource::OfficialQuota:
      return "official_quota";
  }
  return "byok";
}

std::optional<ApiSource> api_source_from_token(std::string_view token) {
  if (token == "byok") {
    return ApiSource::Byok;
  }
  if (token == "official_quota") {
    return ApiSource::OfficialQuota;
  }
  return std::nullopt;
}

std::string_view access_level_token(AccessLevel level) {
  switch (level) {
    case AccessLevel::Standard:
      return "standard";
    case AccessLevel::Extended:
      return "extended";
    case AccessLevel::Full:
      return "full";
  }
  return "standard";
}

std::optional<AccessLevel> access_level_from_token(std::string_view token) {
  if (token == "standard") {
    return AccessLevel::Standard;
  }
  if (token == "extended") {
    return AccessLevel::Extended;
  }
  if (token == "full") {
    return AccessLevel::Full;
  }
  return std::nullopt;
}

std::string access_level_label(AccessLevel level) {
  switch (level) {
    case AccessLevel::Standard:
      return "标准";
    case AccessLevel::Extended:
      return "扩展";
    case AccessLevel::Full:
      return "完全权限";
  }
  return "标准";
}

bool effective_prompt_plugin_enabled(const Settings& settings) {
  return prompt_plugin_forced(settings) || settings.prompt_plugin_enabled;
}

bool prompt_plugin_forced(const Settings& settings) {
  return settings.api_source == ApiSource::OfficialQuota;
}

std::string redact_secrets(std::string_view input,
                           const std::vector<std::string_view>& secrets) {
  std::string output(input);
  for (const std::string_view secret : secrets) {
    if (secret.empty()) {
      continue;
    }
    std::size_t position = 0;
    while ((position = output.find(std::string(secret), position)) != std::string::npos) {
      output.replace(position, secret.size(), "***");
      position += 3;
    }
  }
  return output;
}

}  // namespace ft::ai
