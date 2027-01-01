#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ai/ai_paths.h"

namespace ft::ai {

// Liuguang quota API ("流光限额 API（官方）"). The production deployment is
// HTTPS; keep this default in one place so the settings overlay and the GUI
// client always target the same service.
inline constexpr const char* kOfficialBaseUrl =
    "https://8.133.162.243.sslip.io/v1";
inline constexpr const char* kOfficialOrigin =
    "https://8.133.162.243.sslip.io";
inline constexpr const char* kOfficialDefaultModel = "deepseek-flash";
// Daily official usage requires a bound GitHub account. Anonymous device quota
// must not be offered as a usable path; keep the exact guidance in one place.
inline constexpr const char* kOfficialLoginRequiredMessage =
    "每日使用需先登录：AI 设置 → 账号与额度 → GitHub 登录；没有 GitHub 请联系作者开号";

// Tests and self-hosted deployments may point the official source at another
// compatible server with LIUGUANG_OFFICIAL_BASE_URL. The value must be an
// http(s) URL; malformed values fall back to kOfficialBaseUrl.
[[nodiscard]] std::string official_base_url();
// Derives the service origin from an API base URL (strips a trailing /v1).
[[nodiscard]] std::string official_origin(std::string_view base_url);
[[nodiscard]] std::string official_api_endpoint(std::string_view base_url,
                                                std::string_view path);

// Device token storage. It lives next to the BYOK key in the AI data directory
// (ai/device-token, owner-only on POSIX) and is never written into settings.
[[nodiscard]] std::string read_device_token(const Paths& paths);
[[nodiscard]] bool valid_device_token(std::string_view token);
struct TokenSaveResult {
  bool ok = true;
  std::string error;
};
[[nodiscard]] TokenSaveResult write_device_token(const Paths& paths,
                                                 std::string_view token);
[[nodiscard]] TokenSaveResult remove_device_token(const Paths& paths);

struct AccountInfo {
  bool bound = false;
  std::string provider;
  std::string login;
  long long max_devices = 0;
};

struct QuotaLimit {
  std::string scope;
  bool unlimited = false;
  std::optional<long long> limit;
  std::optional<long long> used;
  std::optional<long long> remaining;
};

struct QuotaInfo {
  bool present = false;
  bool unlimited = false;
  std::string mode;
  std::string primary_scope;
  std::string day;
  std::string timezone;
  std::string resets_at;
  std::optional<long long> daily_limit;
  std::optional<long long> used;
  std::optional<long long> remaining;
  std::vector<QuotaLimit> limits;
};

struct MeInfo {
  std::string device_id;
  AccountInfo account;
  QuotaInfo quota;
};

struct RegisterResult {
  bool ok = false;
  std::string error;
  std::string device_id;
  std::string token;
};

struct MeResult {
  bool ok = false;
  std::string error;
  MeInfo me;
};

struct GithubLoginInfo {
  // "pending" while waiting for the user, "bound" after authorization and
  // "unbound" after DELETE /api/account/github.
  std::string status;
  std::string flow_id;
  std::string user_code;
  std::string verification_uri;
  long long expires_in = 0;
  long long interval = 0;
  long long retry_after = 0;
  AccountInfo account;
};

struct GithubResult {
  bool ok = false;
  std::string error;
  GithubLoginInfo login;
};

// Machine-readable view of the error envelope used by every official endpoint.
struct ApiError {
  int status = 0;
  std::string type;
  std::string code;
  std::string message;
  std::string scope;
  std::optional<long long> retry_after_seconds;
  std::optional<long long> limit;
  std::optional<long long> used;
  std::string resets_at;
};

[[nodiscard]] RegisterResult parse_register_response(std::string_view body);
[[nodiscard]] MeResult parse_me_response(std::string_view body);
[[nodiscard]] GithubResult parse_github_response(std::string_view body);
[[nodiscard]] ApiError parse_api_error(int status, std::string_view body,
                                       std::optional<long long> retry_after_seconds =
                                           std::nullopt);

[[nodiscard]] bool is_token_invalid(const ApiError& error);
[[nodiscard]] bool is_quota_exhausted(const ApiError& error);
[[nodiscard]] bool is_login_required(const ApiError& error);

// Single-line, user-facing description of a failed official request. Never
// includes request headers or tokens.
[[nodiscard]] std::string describe_api_error(const ApiError& error,
                                             std::string_view network_error = {});
[[nodiscard]] std::string quota_summary(const MeInfo& me);
[[nodiscard]] std::string account_summary(const MeInfo& me);

// DSH reports the provider's response text in its runner error. These helpers
// recognise the official service's terminal conditions so the host can show a
// clear message, refresh /api/me, or mark the device token invalid.
[[nodiscard]] bool text_indicates_quota_exhausted(std::string_view text);
[[nodiscard]] bool text_indicates_rate_limited(std::string_view text);
[[nodiscard]] bool text_indicates_token_invalid(std::string_view text);
[[nodiscard]] bool text_indicates_login_required(std::string_view text);
[[nodiscard]] bool text_indicates_upstream_unconfigured(std::string_view text);
[[nodiscard]] bool text_indicates_network_failure(std::string_view text);

}  // namespace ft::ai
