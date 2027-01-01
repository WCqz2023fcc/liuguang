#include "ai/ai_official.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ft::ai {
namespace {

std::string trim_copy(std::string_view value) {
  const auto not_space = [](unsigned char character) {
    return std::isspace(character) == 0;
  };
  const auto begin = std::find_if(value.begin(), value.end(), not_space);
  if (begin == value.end()) {
    return {};
  }
  const auto end = std::find_if(value.rbegin(), value.rend(), not_space).base();
  return std::string(begin, end);
}

std::string lower_copy(std::string_view value) {
  std::string lower(value);
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return lower;
}

std::string compact_single_line(std::string_view value, std::size_t limit) {
  std::string output;
  output.reserve(std::min(value.size(), limit));
  bool previous_space = false;
  for (const char character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (std::isspace(byte) != 0 || byte < 0x20) {
      if (!previous_space && !output.empty()) {
        output.push_back(' ');
      }
      previous_space = true;
      continue;
    }
    previous_space = false;
    if (output.size() < limit) {
      output.push_back(character);
    }
  }
  while (!output.empty() && output.back() == ' ') {
    output.pop_back();
  }
  if (value.size() > limit && output.size() >= limit) {
    output += "…";
  }
  return output;
}

const nlohmann::json* object_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_object()) {
    return nullptr;
  }
  return &*found;
}

std::string string_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_string()) {
    return {};
  }
  return found->get<std::string>();
}

bool bool_field(const nlohmann::json& object, const char* key, bool fallback = false) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_boolean()) {
    return fallback;
  }
  return found->get<bool>();
}

std::optional<long long> integer_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || found->is_null()) {
    return std::nullopt;
  }
  if (found->is_number_unsigned()) {
    const unsigned long long value = found->get<unsigned long long>();
    if (value <= static_cast<unsigned long long>(LLONG_MAX)) {
      return static_cast<long long>(value);
    }
    return std::nullopt;
  }
  if (found->is_number_integer()) {
    return found->get<long long>();
  }
  return std::nullopt;
}

AccountInfo parse_account(const nlohmann::json& object) {
  AccountInfo account;
  const nlohmann::json* source = &object;
  if (const nlohmann::json* nested = object_field(object, "account"); nested != nullptr) {
    source = nested;
  }
  account.bound = bool_field(*source, "bound", false);
  account.provider = string_field(*source, "provider");
  account.login = string_field(*source, "login");
  if (const auto max_devices = integer_field(*source, "max_devices");
      max_devices.has_value()) {
    account.max_devices = *max_devices;
  }
  return account;
}

bool parse_quota(const nlohmann::json& object, QuotaInfo& quota, std::string& error) {
  const nlohmann::json* source = object_field(object, "quota");
  if (source == nullptr) {
    error = "额度响应缺少 quota 对象";
    return false;
  }
  quota.present = true;
  quota.mode = string_field(*source, "mode");
  quota.primary_scope = string_field(*source, "primary_scope");
  quota.day = string_field(*source, "day");
  quota.timezone = string_field(*source, "timezone");
  quota.resets_at = string_field(*source, "resets_at");
  quota.daily_limit = integer_field(*source, "daily_limit");
  quota.used = integer_field(*source, "used");
  quota.remaining = integer_field(*source, "remaining");
  quota.unlimited =
      bool_field(*source, "unlimited", false) ||
      (quota.daily_limit.has_value() && *quota.daily_limit == 0);
  const auto limits = source->find("limits");
  if (limits != source->end()) {
    if (!limits->is_array()) {
      error = "额度响应中的 limits 必须是数组";
      return false;
    }
    for (const nlohmann::json& entry : *limits) {
      if (!entry.is_object()) {
        continue;
      }
      QuotaLimit limit;
      limit.scope = string_field(entry, "scope");
      limit.limit = integer_field(entry, "limit");
      limit.used = integer_field(entry, "used");
      limit.remaining = integer_field(entry, "remaining");
      limit.unlimited =
          bool_field(entry, "unlimited", false) ||
          (limit.limit.has_value() && *limit.limit == 0);
      quota.limits.push_back(std::move(limit));
    }
  }
  return true;
}

std::string http_suffix(const ApiError& error) {
  std::string suffix = "（HTTP " + std::to_string(error.status);
  if (!error.code.empty()) {
    suffix += " " + error.code;
  }
  suffix += "）";
  return suffix;
}

bool contains_lower(const std::string& haystack_lower, std::string_view needle) {
  return haystack_lower.find(needle) != std::string::npos;
}

std::string with_message(std::string prefix, const std::string& message) {
  if (!message.empty()) {
    prefix += "：" + compact_single_line(message, 400);
  }
  return prefix;
}

}  // namespace

std::string official_base_url() {
  const char* raw = std::getenv("LIUGUANG_OFFICIAL_BASE_URL");
  if (raw == nullptr) {
    return kOfficialBaseUrl;
  }
  std::string value = trim_copy(raw);
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  const std::string lower = lower_copy(value);
  if (value.empty() ||
      (lower.rfind("http://", 0) != 0 && lower.rfind("https://", 0) != 0) ||
      std::any_of(value.begin(), value.end(),
                  [](unsigned char character) { return std::isspace(character) != 0; })) {
    return kOfficialBaseUrl;
  }
  return value;
}

std::string official_origin(std::string_view base_url) {
  std::string value = trim_copy(base_url);
  if (value.empty()) {
    value = kOfficialBaseUrl;
  }
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  if (value.size() > 3 && value.compare(value.size() - 3, 3, "/v1") == 0) {
    value.resize(value.size() - 3);
  }
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  if (value.empty()) {
    return kOfficialOrigin;
  }
  return value;
}

std::string official_api_endpoint(std::string_view base_url, std::string_view path) {
  std::string endpoint = official_origin(base_url);
  if (!path.empty() && path.front() != '/') {
    endpoint.push_back('/');
  }
  endpoint.append(path);
  return endpoint;
}

std::string read_device_token(const Paths& paths) {
  std::ifstream stream(paths.device_token_file(), std::ios::binary);
  if (!stream) {
    return {};
  }
  std::string token((std::istreambuf_iterator<char>(stream)),
                    std::istreambuf_iterator<char>());
  return trim_copy(token);
}

bool valid_device_token(std::string_view token) {
  if (token.empty() || token.size() > 1024) {
    return false;
  }
  return std::none_of(token.begin(), token.end(), [](unsigned char character) {
    return character <= 0x20 || character == 0x7f;
  });
}

TokenSaveResult write_device_token(const Paths& paths, std::string_view token) {
  TokenSaveResult result;
  const std::string normalized = trim_copy(token);
  if (!valid_device_token(normalized)) {
    result.ok = false;
    result.error = "设备令牌格式无效，不能写入";
    return result;
  }
  std::error_code ec;
  std::filesystem::create_directories(paths.ai_dir(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法创建 AI 数据目录：" + ec.message();
    return result;
  }
  const std::filesystem::path file = paths.device_token_file();
#ifdef _WIN32
  std::ofstream stream(file, std::ios::binary | std::ios::trunc);
  if (!stream) {
    result.ok = false;
    result.error = "无法写入 " + file.string();
    return result;
  }
  stream.write(normalized.data(), static_cast<std::streamsize>(normalized.size()));
  if (!stream) {
    result.ok = false;
    result.error = "写入设备令牌失败 " + file.string();
  }
  return result;
#else
  const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) {
    result.ok = false;
    result.error = "无法写入设备令牌 " + file.string();
    return result;
  }
  std::size_t written = 0;
  while (written < normalized.size()) {
    const ssize_t chunk =
        ::write(fd, normalized.data() + written, normalized.size() - written);
    if (chunk <= 0) {
      ::close(fd);
      result.ok = false;
      result.error = "写入设备令牌失败 " + file.string();
      return result;
    }
    written += static_cast<std::size_t>(chunk);
  }
  ::fchmod(fd, S_IRUSR | S_IWUSR);
  ::close(fd);
  return result;
#endif
}

TokenSaveResult remove_device_token(const Paths& paths) {
  TokenSaveResult result;
  std::error_code ec;
  std::filesystem::remove(paths.device_token_file(), ec);
  if (ec) {
    result.ok = false;
    result.error = "无法删除设备令牌：" + ec.message();
  }
  return result;
}

RegisterResult parse_register_response(std::string_view body) {
  RegisterResult result;
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(body);
  } catch (const std::exception& error) {
    result.error = "设备注册响应不是有效的 JSON：" + std::string(error.what());
    return result;
  }
  if (!document.is_object()) {
    result.error = "设备注册响应必须是 JSON 对象";
    return result;
  }
  result.device_id = trim_copy(string_field(document, "device_id"));
  result.token = trim_copy(string_field(document, "token"));
  if (result.device_id.empty()) {
    result.error = "设备注册响应缺少 device_id";
    return result;
  }
  if (!valid_device_token(result.token)) {
    result.error = "设备注册响应缺少有效的 token";
    result.token.clear();
    return result;
  }
  result.ok = true;
  return result;
}

MeResult parse_me_response(std::string_view body) {
  MeResult result;
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(body);
  } catch (const std::exception& error) {
    result.error = "额度响应不是有效的 JSON：" + std::string(error.what());
    return result;
  }
  if (!document.is_object()) {
    result.error = "额度响应必须是 JSON 对象";
    return result;
  }
  result.me.device_id = trim_copy(string_field(document, "device_id"));
  if (result.me.device_id.empty()) {
    result.error = "额度响应缺少 device_id";
    return result;
  }
  result.me.account = parse_account(document);
  if (!parse_quota(document, result.me.quota, result.error)) {
    return result;
  }
  result.ok = true;
  return result;
}

GithubResult parse_github_response(std::string_view body) {
  GithubResult result;
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(body);
  } catch (const std::exception& error) {
    result.error = "GitHub 登录响应不是有效的 JSON：" + std::string(error.what());
    return result;
  }
  if (!document.is_object()) {
    result.error = "GitHub 登录响应必须是 JSON 对象";
    return result;
  }
  GithubLoginInfo login;
  login.status = string_field(document, "status");
  if (login.status == "pending") {
    login.flow_id = string_field(document, "flow_id");
    login.user_code = string_field(document, "user_code");
    login.verification_uri = string_field(document, "verification_uri");
    login.expires_in = integer_field(document, "expires_in").value_or(0);
    login.interval = integer_field(document, "interval").value_or(0);
    login.retry_after = integer_field(document, "retry_after").value_or(0);
    if (login.flow_id.empty() || login.user_code.empty() ||
        login.verification_uri.empty()) {
      result.error = "GitHub 登录响应缺少流程信息";
      return result;
    }
  } else if (login.status == "bound" || login.status == "unbound") {
    login.account = parse_account(document);
    login.account.bound = login.status == "bound";
  } else {
    result.error = "未知的 GitHub 登录状态：" +
                   (login.status.empty() ? std::string("（空）") : login.status);
    return result;
  }
  result.ok = true;
  result.login = std::move(login);
  return result;
}

ApiError parse_api_error(int status, std::string_view body,
                         std::optional<long long> retry_after_seconds) {
  ApiError error;
  error.status = status;
  error.retry_after_seconds = retry_after_seconds;
  if (body.empty()) {
    return error;
  }
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(body);
  } catch (const std::exception&) {
    return error;
  }
  if (!document.is_object()) {
    return error;
  }
  const nlohmann::json* source = &document;
  if (const auto found = document.find("error"); found != document.end()) {
    if (found->is_object()) {
      source = &*found;
    } else if (found->is_string()) {
      error.message = found->get<std::string>();
      source = &document;
    }
  }
  error.type = string_field(*source, "type");
  if (error.type.empty()) {
    error.type = string_field(document, "type");
  }
  error.code = string_field(*source, "code");
  if (error.code.empty()) {
    error.code = string_field(document, "code");
  }
  error.message = string_field(*source, "message");
  if (error.message.empty()) {
    error.message = string_field(document, "message");
  }
  error.scope = string_field(*source, "scope");
  if (error.scope.empty()) {
    error.scope = string_field(document, "scope");
  }
  if (!error.retry_after_seconds.has_value()) {
    error.retry_after_seconds = integer_field(*source, "retry_after");
    if (!error.retry_after_seconds.has_value()) {
      error.retry_after_seconds = integer_field(document, "retry_after");
    }
  }
  error.limit = integer_field(*source, "limit");
  if (!error.limit.has_value()) {
    error.limit = integer_field(document, "limit");
  }
  error.used = integer_field(*source, "used");
  if (!error.used.has_value()) {
    error.used = integer_field(document, "used");
  }
  error.resets_at = string_field(*source, "resets_at");
  if (error.resets_at.empty()) {
    error.resets_at = string_field(document, "resets_at");
  }
  if (error.resets_at.empty()) {
    if (const nlohmann::json* quota = object_field(*source, "quota"); quota != nullptr) {
      error.resets_at = string_field(*quota, "resets_at");
    }
  }
  if (error.resets_at.empty()) {
    if (const nlohmann::json* quota = object_field(document, "quota"); quota != nullptr) {
      error.resets_at = string_field(*quota, "resets_at");
    }
  }
  return error;
}

bool is_token_invalid(const ApiError& error) {
  return error.status == 401 || error.code == "invalid_api_key";
}

bool is_quota_exhausted(const ApiError& error) {
  return error.code == "daily_quota_exceeded" || error.code == "insufficient_quota" ||
         error.type == "insufficient_quota";
}

bool is_login_required(const ApiError& error) {
  return error.code == "login_required";
}

std::string describe_api_error(const ApiError& error, std::string_view network_error) {
  if (error.status == 0) {
    std::string message = "无法连接流光限额服务";
    const std::string detail = compact_single_line(network_error, 200);
    if (!detail.empty()) {
      message += "：" + detail;
    }
    return message + "，请检查网络后重试";
  }
  if (is_token_invalid(error)) {
    return std::string("官方设备令牌已失效（HTTP 401），请在 AI 助手设置面板的“账号与额度”中重新注册设备；") +
           kOfficialLoginRequiredMessage;
  }
  if (is_login_required(error)) {
    return std::string(kOfficialLoginRequiredMessage) +
           "（HTTP 403 login_required）";
  }
  if (is_quota_exhausted(error)) {
    std::string message = with_message("官方额度已用尽", error.message);
    message += http_suffix(error);
    if (error.retry_after_seconds.has_value()) {
      message += "，Retry-After " + std::to_string(*error.retry_after_seconds) + " 秒";
    }
    message += "；请等待额度重置后重试；如尚未登录 GitHub，请先登录后再使用";
    return message;
  }
  if (error.code == "registration_limit_exceeded") {
    std::string message = with_message("设备注册次数已达上限", error.message);
    if (!error.resets_at.empty()) {
      message += "，额度重置于 " + error.resets_at;
    }
    message += http_suffix(error);
    return message;
  }
  if (error.code == "upstream_not_configured") {
    return with_message("流光限额服务尚未配置上游模型（upstream_not_configured）",
                        error.message);
  }
  if (error.code == "github_not_configured") {
    return with_message("流光限额服务尚未配置 GitHub 登录（github_not_configured）",
                        error.message);
  }
  if (error.code == "github_access_denied") {
    return "GitHub 授权已取消（HTTP 403 github_access_denied）";
  }
  if (error.code == "github_flow_expired") {
    return "GitHub 登录流程已过期，请重新开始绑定（HTTP 410 github_flow_expired）";
  }
  if (error.code == "github_flow_not_found") {
    return "GitHub 登录流程不存在，请重新开始绑定（HTTP 404 github_flow_not_found）";
  }
  if (error.code == "account_device_limit") {
    return "该 GitHub 账号绑定的设备数已达上限，请先在旧设备解绑（HTTP 409 account_device_limit）";
  }
  if (error.code == "device_already_bound") {
    return "该设备已绑定其他 GitHub 账号，请先解绑（HTTP 409 device_already_bound）";
  }
  if (error.code == "invalid_recipe") {
    return with_message("配方校验失败，无法分享", error.message) + http_suffix(error);
  }
  if (error.code == "invalid_json") {
    return "请求内容不是有效的 JSON（HTTP 400 invalid_json）";
  }
  if (error.code == "invalid_zip") {
    return "诊断包不是有效的 ZIP 文件或内容为空（HTTP 400 invalid_zip）";
  }
  if (error.code == "recipe_not_found") {
    return "分享码不存在或已过期（HTTP 404 recipe_not_found）";
  }
  if (error.code == "diagnostic_not_found") {
    return "诊断包回执码不存在或已过期（HTTP 404 diagnostic_not_found）";
  }
  if (error.code == "not_owner") {
    return "只能删除自己账号上传的配方分享（HTTP 403 not_owner）";
  }
  if (error.code == "request_too_large" || error.status == 413) {
    std::string message = "上传内容超过服务器大小上限";
    if (error.limit.has_value()) {
      message += "（上限 " + std::to_string(*error.limit) + " 字节）";
    }
    message += http_suffix(error);
    if (!error.message.empty()) {
      message += "：" + compact_single_line(error.message, 200);
    }
    return message;
  }
  if (error.code == "share_limit_exceeded") {
    std::string label = "云端分享数量已达上限";
    if (error.scope == "recipe_active") {
      label = "活跃配方分享数量已达上限";
    } else if (error.scope == "diagnostic_active") {
      label = "活跃诊断包分享数量已达上限";
    }
    std::string message = label;
    if (error.limit.has_value()) {
      message += "（上限 " + std::to_string(*error.limit) + " 个";
      if (error.used.has_value()) {
        message += "，已用 " + std::to_string(*error.used) + " 个";
      }
      message += "）";
    } else if (error.used.has_value()) {
      message += "（已用 " + std::to_string(*error.used) + " 个）";
    }
    message += "，请先删除旧的分享或等待过期后重试";
    message += http_suffix(error);
    return message;
  }
  if (error.code == "share_rate_limit_exceeded") {
    std::string message = "云端分享请求被限流";
    if (error.scope == "recipe_upload") {
      message = "今日配方分享上传次数已达上限";
    } else if (error.scope == "diagnostic_upload") {
      message = "今日诊断包上传次数已达上限";
    } else if (error.scope == "recipe_fetch") {
      message = "分享码读取次数已达上限（按 IP）";
    } else if (error.scope == "diagnostic_fetch") {
      message = "诊断包回执码读取次数已达上限（按 IP）";
    }
    if (error.limit.has_value()) {
      message += "（上限 " + std::to_string(*error.limit) + " 次/天";
      if (error.used.has_value()) {
        message += "，已用 " + std::to_string(*error.used) + " 次";
      }
      if (!error.resets_at.empty()) {
        message += "，额度重置于 " + error.resets_at;
      }
      message += "）";
    } else if (!error.resets_at.empty()) {
      message += "，额度重置于 " + error.resets_at;
    }
    message += http_suffix(error);
    if (error.retry_after_seconds.has_value()) {
      message += "，Retry-After " + std::to_string(*error.retry_after_seconds) + " 秒";
    }
    message += "；请稍后重试";
    return message;
  }
  if (error.code == "method_not_allowed" || error.status == 405) {
    return "服务器不允许该请求方法（HTTP 405 method_not_allowed）";
  }
  if (error.status == 429) {
    std::string message = with_message("请求被限流或额度受限", error.message);
    message += http_suffix(error);
    if (error.retry_after_seconds.has_value()) {
      message += "，Retry-After " + std::to_string(*error.retry_after_seconds) + " 秒";
    }
    message += "；请稍后重试";
    return message;
  }
  std::string message = "流光限额服务请求失败";
  message += http_suffix(error);
  if (!error.message.empty()) {
    message += "：" + compact_single_line(error.message, 400);
  } else if (!error.type.empty() && error.type != error.code) {
    message += "：" + compact_single_line(error.type, 120);
  }
  return message;
}

std::string quota_summary(const MeInfo& me) {
  const QuotaInfo& quota = me.quota;
  if (!quota.present) {
    return "官方额度信息不可用";
  }
  if (!me.account.bound && quota.daily_limit.has_value() &&
      *quota.daily_limit == 0) {
    return "未登录 GitHub，登录后显示账号额度";
  }
  std::string summary;
  if (quota.primary_scope == "account") {
    summary = "账号额度：";
  } else if (quota.primary_scope == "device") {
    summary = "设备额度：";
  } else {
    summary = "官方额度：";
  }
  if (quota.unlimited) {
    summary += "今日不限";
    if (quota.used.has_value()) {
      summary += "（今日已用 " + std::to_string(*quota.used) + " tokens）";
    }
  } else if (quota.remaining.has_value() && quota.daily_limit.has_value()) {
    summary += "剩余 " + std::to_string(*quota.remaining) + " / 每日上限 " +
               std::to_string(*quota.daily_limit) + " tokens";
    if (quota.used.has_value()) {
      summary += "（今日已用 " + std::to_string(*quota.used) + " tokens）";
    }
  } else if (quota.remaining.has_value()) {
    summary += "剩余 " + std::to_string(*quota.remaining) + " tokens";
  } else {
    summary += "额度未知";
  }
  if (!quota.resets_at.empty()) {
    summary += "，重置于 " + quota.resets_at;
  }
  return summary;
}

std::string account_summary(const MeInfo& me) {
  if (!me.account.bound) {
    return "GitHub：未绑定（每日使用需先登录）";
  }
  std::string summary = "GitHub：已绑定";
  if (!me.account.login.empty()) {
    summary += " " + me.account.login;
  }
  summary += "（使用账号额度";
  if (me.account.max_devices > 0) {
    summary += "，最多 " + std::to_string(me.account.max_devices) + " 台设备";
  }
  summary += "）";
  return summary;
}

bool text_indicates_quota_exhausted(std::string_view text) {
  const std::string lower = lower_copy(text);
  return contains_lower(lower, "daily_quota_exceeded") ||
         contains_lower(lower, "insufficient_quota") ||
         contains_lower(lower, "insufficient quota") ||
         contains_lower(lower, "quota exceeded") ||
         contains_lower(lower, "exceeded your current quota") ||
         contains_lower(lower, "额度已用完") ||
         contains_lower(lower, "额度用尽") ||
         contains_lower(lower, "配额已用完");
}

bool text_indicates_rate_limited(std::string_view text) {
  const std::string lower = lower_copy(text);
  return contains_lower(lower, "upstream_rate_limited") ||
         contains_lower(lower, "rate_limit_error") ||
         contains_lower(lower, "rate limit") ||
         contains_lower(lower, "too many requests");
}

bool text_indicates_token_invalid(std::string_view text) {
  const std::string lower = lower_copy(text);
  return contains_lower(lower, "invalid_api_key") ||
         contains_lower(lower, "invalid api key") ||
         contains_lower(lower, "incorrect api key") ||
         contains_lower(lower, "bearer token 无效") ||
         contains_lower(lower, "令牌已失效") ||
         (contains_lower(lower, "device token") && contains_lower(lower, "invalid"));
}

bool text_indicates_login_required(std::string_view text) {
  const std::string lower = lower_copy(text);
  return contains_lower(lower, "login_required") ||
         contains_lower(lower, "每日使用需先登录 github");
}

bool text_indicates_upstream_unconfigured(std::string_view text) {
  return contains_lower(lower_copy(text), "upstream_not_configured");
}

bool text_indicates_network_failure(std::string_view text) {
  const std::string lower = lower_copy(text);
  return contains_lower(lower, "econnrefused") ||
         contains_lower(lower, "econnreset") ||
         contains_lower(lower, "enotfound") ||
         contains_lower(lower, "etimedout") ||
         contains_lower(lower, "fetch failed") ||
         contains_lower(lower, "connection refused") ||
         contains_lower(lower, "network is unreachable") ||
         contains_lower(lower, "getaddrinfo") ||
         contains_lower(lower, "socket hang up");
}

}  // namespace ft::ai
