#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "ai/ai_official.h"
#include "ai/ai_paths.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

ft::ai::Paths test_paths(const ft::test::TempDir& dir) {
  return ft::ai::Paths::for_data_dir(dir.path);
}

}  // namespace

TEST(AiOfficial, DefaultEndpointAndApiRoutes) {
  EXPECT_EQ(std::string(kOfficialBaseUrl), "https://8.133.162.243.sslip.io/v1");
  EXPECT_EQ(std::string(kOfficialOrigin), "https://8.133.162.243.sslip.io");
  EXPECT_EQ(std::string(kOfficialDefaultModel), "deepseek-flash");
  EXPECT_EQ(std::string(kOfficialLoginRequiredMessage),
            "每日使用需先登录：AI 设置 → 账号与额度 → GitHub 登录；没有 GitHub 请联系作者开号");

  EXPECT_EQ(official_origin("https://8.133.162.243.sslip.io/v1"),
            "https://8.133.162.243.sslip.io");
  EXPECT_EQ(official_origin("http://127.0.0.1:18081/v1/"),
            "http://127.0.0.1:18081");
  EXPECT_EQ(official_origin("http://127.0.0.1:18081"),
            "http://127.0.0.1:18081");
  EXPECT_EQ(official_api_endpoint("http://127.0.0.1:18081/v1",
                                 "/api/device/register"),
            "http://127.0.0.1:18081/api/device/register");
  EXPECT_EQ(official_api_endpoint("http://127.0.0.1:18081/v1", "api/me"),
            "http://127.0.0.1:18081/api/me");
  EXPECT_FALSE(official_base_url().empty());
}

TEST(AiOfficial, DeviceTokenIsStoredOwnerOnlyAndNeverInSettings) {
  ft::test::TempDir dir;
  const auto paths = test_paths(dir);
  EXPECT_TRUE(paths.device_token_file().filename() == "device-token");
  EXPECT_TRUE(read_device_token(paths).empty());

  const TokenSaveResult saved = write_device_token(paths, "  lgd_owner_token\n");
  ASSERT_TRUE(saved.ok) << saved.error;
  EXPECT_EQ(read_device_token(paths), "lgd_owner_token");
  EXPECT_FALSE(std::filesystem::exists(paths.settings_file()));

#ifndef _WIN32
  const auto permissions =
      std::filesystem::status(paths.device_token_file()).permissions();
  EXPECT_TRUE((permissions & std::filesystem::perms::group_all) ==
              std::filesystem::perms::none);
  EXPECT_TRUE((permissions & std::filesystem::perms::others_all) ==
              std::filesystem::perms::none);
#endif

  EXPECT_FALSE(valid_device_token(""));
  EXPECT_FALSE(valid_device_token("lgd two tokens"));
  EXPECT_FALSE(valid_device_token("lgd\ninjected"));
  EXPECT_FALSE(write_device_token(paths, "lgd\ninjected").ok);
  EXPECT_EQ(read_device_token(paths), "lgd_owner_token");

  const TokenSaveResult removed = remove_device_token(paths);
  ASSERT_TRUE(removed.ok) << removed.error;
  EXPECT_TRUE(read_device_token(paths).empty());
}

TEST(AiOfficial, RegisterResponseMustContainDeviceAndToken) {
  const RegisterResult parsed = parse_register_response(
      R"({"device_id":"dev_abc123","token":"lgd_abc123","token_type":"Bearer"})");
  ASSERT_TRUE(parsed.ok) << parsed.error;
  EXPECT_EQ(parsed.device_id, "dev_abc123");
  EXPECT_EQ(parsed.token, "lgd_abc123");

  EXPECT_FALSE(parse_register_response("not json").ok);
  EXPECT_FALSE(parse_register_response(R"([])").ok);
  EXPECT_FALSE(parse_register_response(R"({"device_id":"dev"})").ok);
  EXPECT_FALSE(
      parse_register_response(R"({"device_id":"dev","token":"bad token"})").ok);
  EXPECT_FALSE(parse_register_response(R"({"token":"lgd_abc"})").ok);
}

TEST(AiOfficial, MeResponseParsesQuotaLimitsAndAccount) {
  const MeResult anonymous = parse_me_response(R"({
    "device_id": "dev_abc123",
    "account": {"bound": false, "provider": null, "login": null, "max_devices": 3},
    "quota": {
      "mode": "anonymous",
      "primary_scope": "device",
      "day": "2026-12-27",
      "timezone": "Asia/Shanghai",
      "resets_at": "2026-12-27T16:00:00.000Z",
      "daily_limit": 30000,
      "used": 12,
      "remaining": 29988,
      "limits": [
        {"scope": "device", "limit": 30000, "used": 12, "remaining": 29988, "unlimited": false},
        {"scope": "ip", "limit": 0, "used": 12, "remaining": null, "unlimited": true}
      ]
    }
  })");
  ASSERT_TRUE(anonymous.ok) << anonymous.error;
  EXPECT_EQ(anonymous.me.device_id, "dev_abc123");
  EXPECT_FALSE(anonymous.me.account.bound);
  EXPECT_EQ(anonymous.me.account.max_devices, 3);
  EXPECT_TRUE(anonymous.me.quota.present);
  EXPECT_EQ(anonymous.me.quota.mode, "anonymous");
  EXPECT_EQ(anonymous.me.quota.primary_scope, "device");
  EXPECT_EQ(anonymous.me.quota.resets_at, "2026-12-27T16:00:00.000Z");
  ASSERT_TRUE(anonymous.me.quota.daily_limit.has_value());
  EXPECT_EQ(*anonymous.me.quota.daily_limit, 30000);
  ASSERT_TRUE(anonymous.me.quota.used.has_value());
  EXPECT_EQ(*anonymous.me.quota.used, 12);
  ASSERT_TRUE(anonymous.me.quota.remaining.has_value());
  EXPECT_EQ(*anonymous.me.quota.remaining, 29988);
  ASSERT_EQ(anonymous.me.quota.limits.size(), 2U);
  EXPECT_EQ(anonymous.me.quota.limits[0].scope, "device");
  EXPECT_FALSE(anonymous.me.quota.limits[0].unlimited);
  EXPECT_TRUE(anonymous.me.quota.limits[1].unlimited);
  EXPECT_FALSE(anonymous.me.quota.limits[1].remaining.has_value());

  const std::string quota = quota_summary(anonymous.me);
  EXPECT_NE(quota.find("设备额度"), std::string::npos);
  EXPECT_NE(quota.find("剩余 29988 / 每日上限 30000 tokens"), std::string::npos);
  EXPECT_NE(quota.find("今日已用 12 tokens"), std::string::npos);
  EXPECT_NE(quota.find("2026-12-27T16:00:00.000Z"), std::string::npos);
  const std::string anonymous_account = account_summary(anonymous.me);
  EXPECT_NE(anonymous_account.find("未绑定"), std::string::npos);
  EXPECT_NE(anonymous_account.find("每日使用需先登录"), std::string::npos);
  EXPECT_EQ(anonymous_account.find("匿名"), std::string::npos);

  const MeResult bound = parse_me_response(R"({
    "device_id": "dev_abc123",
    "account": {"bound": true, "provider": "github", "login": "octocat", "max_devices": 3},
    "quota": {
      "mode": "account",
      "primary_scope": "account",
      "day": "2026-12-27",
      "timezone": "Asia/Shanghai",
      "resets_at": "2026-12-27T16:00:00.000Z",
      "daily_limit": 300000,
      "used": 0,
      "remaining": 300000,
      "limits": []
    }
  })");
  ASSERT_TRUE(bound.ok) << bound.error;
  EXPECT_TRUE(bound.me.account.bound);
  EXPECT_EQ(bound.me.account.login, "octocat");
  EXPECT_NE(quota_summary(bound.me).find("账号额度"), std::string::npos);
  const std::string bound_account = account_summary(bound.me);
  EXPECT_NE(bound_account.find("octocat"), std::string::npos);
  EXPECT_NE(bound_account.find("最多 3 台设备"), std::string::npos);

  const MeResult unlimited = parse_me_response(R"({
    "device_id": "dev_abc123",
    "account": {"bound": false, "max_devices": 0},
    "quota": {
      "mode": "anonymous",
      "primary_scope": "device",
      "daily_limit": 0,
      "used": 5,
      "remaining": null,
      "limits": []
    }
  })");
  ASSERT_TRUE(unlimited.ok) << unlimited.error;
  EXPECT_TRUE(unlimited.me.quota.unlimited);
  EXPECT_NE(quota_summary(unlimited.me).find("未登录 GitHub"), std::string::npos);
  EXPECT_EQ(quota_summary(unlimited.me).find("今日不限"), std::string::npos);

  const MeResult bound_unlimited = parse_me_response(R"({
    "device_id": "dev_abc123",
    "account": {"bound": true, "provider": "github", "login": "octocat", "max_devices": 3},
    "quota": {
      "mode": "account",
      "primary_scope": "account",
      "daily_limit": 0,
      "used": 5,
      "remaining": null,
      "limits": []
    }
  })");
  ASSERT_TRUE(bound_unlimited.ok) << bound_unlimited.error;
  EXPECT_NE(quota_summary(bound_unlimited.me).find("今日不限"), std::string::npos);
  EXPECT_NE(quota_summary(bound_unlimited.me).find("已用 5 tokens"),
            std::string::npos);

  EXPECT_FALSE(parse_me_response("not json").ok);
  EXPECT_FALSE(parse_me_response(R"({"device_id":"dev"})").ok);
  EXPECT_FALSE(
      parse_me_response(R"({"device_id":"dev","quota":[]})").ok);
  EXPECT_FALSE(parse_me_response(R"({"quota":{"daily_limit":1}})").ok);
}

TEST(AiOfficial, GithubResponseParsesPendingBoundAndUnbound) {
  const GithubResult pending = parse_github_response(R"({
    "status": "pending",
    "flow_id": "ghf_abc123",
    "user_code": "ABCD-1234",
    "verification_uri": "https://github.com/login/device",
    "expires_in": 900,
    "interval": 5,
    "retry_after": 5
  })");
  ASSERT_TRUE(pending.ok) << pending.error;
  EXPECT_EQ(pending.login.status, "pending");
  EXPECT_EQ(pending.login.flow_id, "ghf_abc123");
  EXPECT_EQ(pending.login.user_code, "ABCD-1234");
  EXPECT_EQ(pending.login.verification_uri, "https://github.com/login/device");
  EXPECT_EQ(pending.login.expires_in, 900);
  EXPECT_EQ(pending.login.interval, 5);
  EXPECT_EQ(pending.login.retry_after, 5);

  const GithubResult bound = parse_github_response(R"({
    "status": "bound",
    "account": {"bound": true, "provider": "github", "login": "octocat", "max_devices": 3}
  })");
  ASSERT_TRUE(bound.ok) << bound.error;
  EXPECT_EQ(bound.login.status, "bound");
  EXPECT_TRUE(bound.login.account.bound);
  EXPECT_EQ(bound.login.account.login, "octocat");

  const GithubResult unbound =
      parse_github_response(R"({"status":"unbound","account":{"bound":false,"max_devices":3}})");
  ASSERT_TRUE(unbound.ok) << unbound.error;
  EXPECT_FALSE(unbound.login.account.bound);

  EXPECT_FALSE(parse_github_response(R"({"status":"pending"})").ok);
  EXPECT_FALSE(parse_github_response(R"({"status":"surprise"})").ok);
  EXPECT_FALSE(parse_github_response("not json").ok);
}

TEST(AiOfficial, ApiErrorsExposeBackendReasonAndTokenState) {
  const ApiError quota = parse_api_error(
      429,
      R"({
        "error": {
          "message": "今日设备额度已用完（上限 30000 tokens），额度将在 2026-12-27T16:00:00.000Z 重置",
          "type": "insufficient_quota",
          "code": "daily_quota_exceeded",
          "scope": "device",
          "quota": {"resets_at": "2026-12-27T16:00:00.000Z"}
        }
      })",
      60);
  EXPECT_TRUE(is_quota_exhausted(quota));
  EXPECT_FALSE(is_token_invalid(quota));
  EXPECT_EQ(quota.scope, "device");
  EXPECT_EQ(quota.resets_at, "2026-12-27T16:00:00.000Z");
  ASSERT_TRUE(quota.retry_after_seconds.has_value());
  EXPECT_EQ(*quota.retry_after_seconds, 60);
  const std::string quota_text = describe_api_error(quota);
  EXPECT_NE(quota_text.find("今日设备额度已用完"), std::string::npos);
  EXPECT_NE(quota_text.find("429"), std::string::npos);
  EXPECT_NE(quota_text.find("daily_quota_exceeded"), std::string::npos);
  EXPECT_NE(quota_text.find("Retry-After 60"), std::string::npos);
  EXPECT_NE(quota_text.find("请等待额度重置后重试"), std::string::npos);
  EXPECT_EQ(quota_text.find('\n'), std::string::npos);

  const ApiError token = parse_api_error(
      401,
      R"({"error":{"message":"Bearer token 无效或缺失","type":"authentication_error","code":"invalid_api_key"}})");
  EXPECT_TRUE(is_token_invalid(token));
  EXPECT_FALSE(is_quota_exhausted(token));
  const std::string token_text = describe_api_error(token);
  EXPECT_NE(token_text.find("令牌已失效"), std::string::npos);
  EXPECT_NE(token_text.find("重新注册"), std::string::npos);
  EXPECT_NE(token_text.find("每日使用需先登录"), std::string::npos);

  const ApiError login = parse_api_error(
      403,
      R"({"error":{"message":"每日使用需先登录 GitHub，或联系作者开号","type":"authentication_error","code":"login_required"}})");
  EXPECT_TRUE(is_login_required(login));
  EXPECT_FALSE(is_token_invalid(login));
  EXPECT_FALSE(is_quota_exhausted(login));
  const std::string login_text = describe_api_error(login);
  EXPECT_NE(login_text.find("每日使用需先登录"), std::string::npos);
  EXPECT_NE(login_text.find("GitHub 登录"), std::string::npos);
  EXPECT_NE(login_text.find("403"), std::string::npos);
  EXPECT_NE(login_text.find("login_required"), std::string::npos);
  EXPECT_EQ(login_text.find('\n'), std::string::npos);

  const ApiError upstream = parse_api_error(
      503, R"({"error":{"message":"上游未配置","code":"upstream_not_configured"}})");
  const std::string upstream_text = describe_api_error(upstream);
  EXPECT_NE(upstream_text.find("upstream_not_configured"), std::string::npos);
  EXPECT_NE(upstream_text.find("尚未配置上游模型"), std::string::npos);

  const ApiError github = parse_api_error(
      503, R"({"error":{"message":"GitHub 未配置","code":"github_not_configured"}})");
  const std::string github_text = describe_api_error(github);
  EXPECT_NE(github_text.find("github_not_configured"), std::string::npos);
  EXPECT_NE(github_text.find("尚未配置 GitHub 登录"), std::string::npos);

  const ApiError registration = parse_api_error(
      429,
      R"({"error":{"message":"今日注册次数已达上限","code":"registration_limit_exceeded","limit":20,"used":20,"resets_at":"2026-12-27T16:00:00.000Z"}})");
  ASSERT_TRUE(registration.limit.has_value());
  EXPECT_EQ(*registration.limit, 20);
  ASSERT_TRUE(registration.used.has_value());
  EXPECT_EQ(*registration.used, 20);
  const std::string registration_text = describe_api_error(registration);
  EXPECT_NE(registration_text.find("注册次数"), std::string::npos);
  EXPECT_NE(registration_text.find("2026-12-27T16:00:00.000Z"), std::string::npos);

  const ApiError offline = parse_api_error(0, {}, std::nullopt);
  const std::string offline_text = describe_api_error(offline, "Connection refused");
  EXPECT_NE(offline_text.find("无法连接流光限额服务"), std::string::npos);
  EXPECT_NE(offline_text.find("Connection refused"), std::string::npos);
}

TEST(AiOfficial, DshFailureTextIndicatorsRecognizeTerminalCases) {
  EXPECT_TRUE(text_indicates_quota_exhausted(
      R"({"error":{"code":"daily_quota_exceeded","type":"insufficient_quota"}})"));
  EXPECT_TRUE(text_indicates_quota_exhausted("今日额度已用完（上限 30000 tokens）"));
  EXPECT_FALSE(text_indicates_quota_exhausted("upstream_rate_limited"));
  EXPECT_TRUE(text_indicates_rate_limited("HTTP 429 upstream_rate_limited"));
  EXPECT_TRUE(text_indicates_rate_limited("Rate limit exceeded"));
  EXPECT_FALSE(text_indicates_rate_limited("upstream_not_configured"));
  EXPECT_TRUE(text_indicates_token_invalid(
      R"({"error":{"code":"invalid_api_key","message":"Bearer token 无效或缺失"}})"));
  EXPECT_FALSE(text_indicates_token_invalid("connection refused"));
  EXPECT_TRUE(text_indicates_login_required(
      R"({"error":{"code":"login_required","message":"每日使用需先登录 GitHub，或联系作者开号"}})"));
  EXPECT_TRUE(text_indicates_login_required("每日使用需先登录 GitHub，或联系作者开号"));
  EXPECT_FALSE(
      text_indicates_login_required("每日使用需先登录：AI 设置 → 账号与额度 → GitHub 登录"));
  EXPECT_TRUE(text_indicates_upstream_unconfigured("HTTP 503 upstream_not_configured"));
  EXPECT_TRUE(text_indicates_network_failure("TypeError: fetch failed"));
  EXPECT_TRUE(text_indicates_network_failure("connect ECONNREFUSED 127.0.0.1:8800"));
  EXPECT_FALSE(text_indicates_network_failure("model returned an empty response"));
}
