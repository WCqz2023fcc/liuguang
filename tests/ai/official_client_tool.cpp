#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTextStream>
#include <QThread>
#include <QUrl>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "ai/ai_official.h"
#include "ai/ai_paths.h"
#include "gui/ai_official_client.h"

namespace {

struct HttpResponse {
  int status = 0;
  QByteArray body;
  QByteArray retry_after;
};

int fail(const QString& message) {
  QTextStream(stderr) << "ai-official-smoke: " << message << '\n';
  return 1;
}

bool wait_until(const std::function<bool()>& predicate, int timeout_ms) {
  QElapsedTimer timer;
  timer.start();
  while (!predicate()) {
    if (timer.elapsed() > timeout_ms) {
      return false;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(10);
  }
  return true;
}

HttpResponse http_request(QNetworkAccessManager& network, const QUrl& url,
                          const QByteArray& verb, const QByteArray& payload,
                          const QString& bearer = {}) {
  QNetworkRequest request{url};
  request.setRawHeader("Accept", "application/json");
  request.setRawHeader("User-Agent", "Liuguang-AI-Test");
  if (!bearer.isEmpty()) {
    request.setRawHeader("Authorization", "Bearer " + bearer.toUtf8());
  }
  QNetworkReply* reply = nullptr;
  if (verb == "POST") {
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    reply = network.post(request, payload);
  } else if (verb == "DELETE") {
    reply = network.deleteResource(request);
  } else {
    reply = network.get(request);
  }
  QEventLoop loop;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  if (!reply->isFinished()) {
    loop.exec();
  }
  HttpResponse response;
  response.status =
      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  response.body = reply->readAll();
  response.retry_after = reply->rawHeader("Retry-After");
  reply->deleteLater();
  return response;
}

bool set_control(QNetworkAccessManager& network, const QString& origin,
                 const QJsonObject& state, QString* error) {
  const QUrl url(origin + QStringLiteral("/__mock/state"));
  const HttpResponse response = http_request(
      network, url, "POST", QJsonDocument(state).toJson(QJsonDocument::Compact));
  if (response.status != 200) {
    *error = QStringLiteral("mock 控制请求失败（HTTP %1）：%2")
                 .arg(response.status)
                 .arg(QString::fromUtf8(response.body));
    return false;
  }
  return true;
}

std::optional<QJsonObject> mock_stats(QNetworkAccessManager& network,
                                      const QString& origin, QString* error) {
  const QUrl url(origin + QStringLiteral("/__mock/stats"));
  const HttpResponse response = http_request(network, url, "GET", {});
  if (response.status != 200) {
    *error = QStringLiteral("mock 统计请求失败（HTTP %1）").arg(response.status);
    return std::nullopt;
  }
  const QJsonDocument document = QJsonDocument::fromJson(response.body);
  if (!document.isObject()) {
    *error = QStringLiteral("mock 统计响应不是 JSON 对象");
    return std::nullopt;
  }
  return document.object();
}

int mock_count(QNetworkAccessManager& network, const QString& origin,
               const QString& path, QString* error) {
  const auto stats = mock_stats(network, origin, error);
  if (!stats.has_value()) {
    return -1;
  }
  return stats->value(QStringLiteral("counts")).toObject().value(path).toInt();
}

bool write_state(QNetworkAccessManager& network, const QString& origin,
                 const QJsonObject& state) {
  QString error;
  if (!set_control(network, origin, state, &error)) {
    fail(error);
    return false;
  }
  return true;
}

QString qtext(const std::string& value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

bool token_file_owner_only(const ft::ai::Paths& paths, const QString& expected,
                           QString* error) {
  const std::string stored = ft::ai::read_device_token(paths);
  if (qtext(stored) != expected) {
    *error = QStringLiteral("device-token 文件内容与客户端 token 不一致");
    return false;
  }
#ifndef _WIN32
  const auto permissions =
      std::filesystem::status(paths.device_token_file()).permissions();
  if ((permissions & std::filesystem::perms::group_all) !=
          std::filesystem::perms::none ||
      (permissions & std::filesystem::perms::others_all) !=
          std::filesystem::perms::none) {
    *error = QStringLiteral("device-token 权限过宽");
    return false;
  }
#endif
  return true;
}

int run_mock(const QString& base_url, const QString& data_dir) {
  const QString origin = qtext(ft::ai::official_origin(base_url.toStdString()));
  const ft::ai::Paths paths =
      ft::ai::Paths::for_data_dir(std::filesystem::path(data_dir.toStdString()));
  ft::gui::OfficialClient client(paths, base_url);
  QNetworkAccessManager control;
  QString error;

  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("github_polls_to_bind"), 2},
                               {QStringLiteral("github_retry_after"), 1}})) {
    return 1;
  }

  client.refreshAll();
  if (!wait_until(
          [&] {
            return !client.registering() &&
                   (client.hasToken() || !client.registrationError().isEmpty());
          },
          10000)) {
    return fail(QStringLiteral("设备注册超时"));
  }
  if (!client.registrationError().isEmpty()) {
    return fail(QStringLiteral("设备注册失败：") + client.registrationError());
  }
  if (!wait_until(
          [&] {
            return (!client.fetchingModels() &&
                    (!client.models().isEmpty() ||
                     !client.modelsError().isEmpty())) &&
                   (!client.fetchingMe() &&
                    (client.hasMe() || !client.meError().isEmpty()));
          },
          10000)) {
    return fail(QStringLiteral("官方模型/额度请求超时"));
  }
  if (!client.modelsError().isEmpty()) {
    return fail(QStringLiteral("官方模型列表失败：") + client.modelsError());
  }
  if (!client.meError().isEmpty()) {
    return fail(QStringLiteral("官方额度请求失败：") + client.meError());
  }
  if (client.token().isEmpty() || !client.token().startsWith(QStringLiteral("lgd_mock_"))) {
    return fail(QStringLiteral("注册返回的设备 token 不符合预期"));
  }
  if (!token_file_owner_only(paths, client.token(), &error)) {
    return fail(error);
  }
  const QStringList expected_models{QStringLiteral("deepseek-flash"),
                                    QStringLiteral("deepseek-v4-pro")};
  if (client.models() != expected_models) {
    return fail(QStringLiteral("模型列表不符合预期：") + client.models().join(','));
  }
  if (!client.hasMe() || client.me().quota.daily_limit.value_or(-1) != 0 ||
      client.me().account.bound) {
    return fail(QStringLiteral("未登录额度或绑定状态不符合预期"));
  }
  QTextStream(stdout) << "ai-official-smoke: register/models/me ok; quota="
                      << qtext(ft::ai::quota_summary(client.me())) << '\n';

  // GitHub Device Flow: start, poll at retry_after, bind, refresh /api/me.
  QElapsedTimer github_timer;
  github_timer.start();
  client.startGithubLogin();
  if (!wait_until(
          [&] {
            return (client.githubActive() && !client.githubUserCode().isEmpty()) ||
                   !client.githubError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("GitHub start 超时"));
  }
  if (!client.githubError().isEmpty()) {
    return fail(QStringLiteral("GitHub start 失败：") + client.githubError());
  }
  if (client.githubUserCode() != QStringLiteral("MOCK-1234") ||
      client.githubVerificationUri() !=
          QStringLiteral("https://github.com/login/device")) {
    return fail(QStringLiteral("GitHub start 返回的 user_code/verification_uri 不符合预期"));
  }
  if (!wait_until(
          [&] {
            return client.me().account.bound ||
                   (!client.githubError().isEmpty() && !client.githubActive());
          },
          12000)) {
    return fail(QStringLiteral("GitHub 轮询绑定超时"));
  }
  if (!client.githubError().isEmpty()) {
    return fail(QStringLiteral("GitHub 绑定失败：") + client.githubError());
  }
  if (github_timer.elapsed() < 1500) {
    return fail(QStringLiteral("GitHub 轮询没有按 retry_after 等待"));
  }
  if (!client.me().account.bound ||
      client.me().account.login != "octocat" ||
      client.me().quota.daily_limit.value_or(-1) != 1000000) {
    return fail(QStringLiteral("绑定后 /api/me 未切换到账号额度"));
  }
  const int polls = mock_count(control, origin,
                               QStringLiteral("/api/account/github/poll"), &error);
  if (polls != 2) {
    return fail(QStringLiteral("GitHub poll 次数不符合预期：%1").arg(polls));
  }
  QTextStream(stdout) << "ai-official-smoke: GitHub start/poll/bound ok (polls="
                      << polls << ", elapsed_ms=" << github_timer.elapsed()
                      << ")\n";

  // 429 on /v1/models: surface the backend reason and do not retry.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("models_rate_limited"), true}})) {
    return 1;
  }
  const int models_before =
      mock_count(control, origin, QStringLiteral("/v1/models"), &error);
  client.fetchModels();
  if (!wait_until(
          [&] {
            return !client.fetchingModels() && !client.modelsError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("429 模型请求未返回明确错误"));
  }
  if (!client.modelsError().contains(QStringLiteral("今日账号额度已用完")) ||
      !client.modelsError().contains(QStringLiteral("429")) ||
      !client.modelsError().contains(QStringLiteral("daily_quota_exceeded")) ||
      !client.modelsError().contains(QStringLiteral("请等待额度重置后重试")) ||
      client.modelsError().contains(client.token())) {
    return fail(QStringLiteral("429 错误信息不符合预期：") + client.modelsError());
  }
  QThread::msleep(400);
  QCoreApplication::processEvents();
  const int models_after =
      mock_count(control, origin, QStringLiteral("/v1/models"), &error);
  if (models_after - models_before != 1) {
    return fail(QStringLiteral("429 后客户端发生了重试：%1 -> %2")
                    .arg(models_before)
                    .arg(models_after));
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("models_rate_limited"), false}})) {
    return 1;
  }
  QTextStream(stdout) << "ai-official-smoke: 429 surfaces backend reason without retry\n";

  // 503 on GitHub start.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("github_configured"), false}})) {
    return 1;
  }
  client.startGithubLogin();
  if (!wait_until(
          [&] {
            return !client.githubBusy() && !client.githubError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("GitHub 503 未返回明确错误"));
  }
  if (!client.githubError().contains(QStringLiteral("github_not_configured")) ||
      !client.githubError().contains(QStringLiteral("尚未配置 GitHub 登录"))) {
    return fail(QStringLiteral("GitHub 503 错误信息不符合预期：") +
                client.githubError());
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("github_configured"), true}})) {
    return 1;
  }
  QTextStream(stdout) << "ai-official-smoke: GitHub 503 clear message\n";

  // Upstream 503 and chat 429 pass through the shared error parser.
  const QString chat_url = base_url + QStringLiteral("/chat/completions");
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("upstream_configured"), false}})) {
    return 1;
  }
  HttpResponse upstream = http_request(
      control, QUrl(chat_url), "POST",
      QByteArrayLiteral(R"({"model":"deepseek-flash","messages":[]})"),
      client.token());
  if (upstream.status != 503) {
    return fail(QStringLiteral("上游未配置时聊天状态码不是 503"));
  }
  const ft::ai::ApiError upstream_error = ft::ai::parse_api_error(
      upstream.status, upstream.body.toStdString());
  const QString upstream_text =
      qtext(ft::ai::describe_api_error(upstream_error));
  if (upstream_error.code != "upstream_not_configured" ||
      !upstream_text.contains(QStringLiteral("尚未配置上游模型"))) {
    return fail(QStringLiteral("503 upstream_not_configured 描述不符合预期"));
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("upstream_configured"), true},
                               {QStringLiteral("chat_rate_limited"), true}})) {
    return 1;
  }
  HttpResponse chat_429 = http_request(
      control, QUrl(chat_url), "POST",
      QByteArrayLiteral(R"({"model":"deepseek-flash","messages":[]})"),
      client.token());
  if (chat_429.status != 429 || chat_429.retry_after.trimmed() != "60") {
    return fail(QStringLiteral("聊天 429 状态码或 Retry-After 不符合预期"));
  }
  std::optional<long long> retry_after = 60;
  const ft::ai::ApiError quota_error = ft::ai::parse_api_error(
      chat_429.status, chat_429.body.toStdString(), retry_after);
  const QString quota_text = qtext(ft::ai::describe_api_error(quota_error));
  if (!ft::ai::is_quota_exhausted(quota_error) ||
      !quota_text.contains(QStringLiteral("今日账号额度已用完")) ||
      !quota_text.contains(QStringLiteral("请等待额度重置后重试")) ||
      !quota_text.contains(QStringLiteral("429"))) {
    return fail(QStringLiteral("聊天 429 未展示后端原因"));
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("chat_rate_limited"), false}})) {
    return 1;
  }
  QTextStream(stdout) << "ai-official-smoke: chat 503/429 parsing ok\n";

  client.unbindGithub();
  if (!wait_until(
          [&] {
            return !client.githubBusy() && !client.fetchingMe() &&
                   client.hasMe() && !client.me().account.bound &&
                   client.me().quota.daily_limit.value_or(-1) == 0;
          },
          5000)) {
    return fail(QStringLiteral("GitHub 解绑后额度状态未恢复"));
  }
  QTextStream(stdout) << "ai-official-smoke: GitHub unbind ok\n";

  // An unbound device gets 403 login_required from the real server; make sure
  // the shared error parser turns it into login guidance.
  const HttpResponse chat_login = http_request(
      control, QUrl(chat_url), "POST",
      QByteArrayLiteral(R"({"model":"deepseek-flash","messages":[]})"),
      client.token());
  if (chat_login.status != 403) {
    return fail(QStringLiteral("未绑定账号时聊天状态码不是 403"));
  }
  const ft::ai::ApiError login_error = ft::ai::parse_api_error(
      chat_login.status, chat_login.body.toStdString());
  const QString login_text = qtext(ft::ai::describe_api_error(login_error));
  if (!ft::ai::is_login_required(login_error) ||
      !login_text.contains(QStringLiteral("每日使用需先登录")) ||
      !login_text.contains(QStringLiteral("GitHub 登录")) ||
      !login_text.contains(QStringLiteral("403")) ||
      !login_text.contains(QStringLiteral("login_required")) ||
      login_text.contains(client.token())) {
    return fail(QStringLiteral("403 login_required 引导不符合预期：") + login_text);
  }
  QTextStream(stdout) << "ai-official-smoke: 403 login_required guidance ok\n";

  // Token invalid -> clear error -> re-register with a new token.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("invalidate_tokens"), true}})) {
    return 1;
  }
  const QString old_token = client.token();
  client.fetchMe();
  if (!wait_until(
          [&] {
            return client.tokenInvalid() && !client.fetchingMe() &&
                   !client.meError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("token 失效后没有明确错误"));
  }
  if (!client.meError().contains(QStringLiteral("令牌已失效")) ||
      !client.meError().contains(QStringLiteral("重新注册")) ||
      !client.meError().contains(QStringLiteral("每日使用需先登录"))) {
    return fail(QStringLiteral("token 失效错误信息不符合预期：") + client.meError());
  }
  client.reregister();
  if (!wait_until(
          [&] {
            return !client.registering() && client.hasToken() &&
                   client.token() != old_token && !client.tokenInvalid();
          },
          10000)) {
    return fail(QStringLiteral("重新注册设备失败"));
  }
  if (!wait_until(
          [&] {
            return (!client.fetchingModels() &&
                    (!client.models().isEmpty() ||
                     !client.modelsError().isEmpty())) &&
                   (!client.fetchingMe() &&
                    (client.hasMe() || !client.meError().isEmpty()));
          },
          10000)) {
    return fail(QStringLiteral("重新注册后的模型/额度请求超时"));
  }
  if (!token_file_owner_only(paths, client.token(), &error)) {
    return fail(error);
  }
  QTextStream(stdout) << "ai-official-smoke: token invalid -> re-register ok\n";

  // Registration 429 uses the same envelope and does not retry.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("registration_limited"), true}})) {
    return 1;
  }
  const ft::ai::Paths limit_paths = ft::ai::Paths::for_data_dir(
      std::filesystem::path((data_dir + QStringLiteral("/register-limit")).toStdString()));
  ft::gui::OfficialClient limited(limit_paths, base_url);
  limited.refreshAll();
  if (!wait_until(
          [&] {
            return !limited.busy() && !limited.registrationError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("注册 429 未返回明确错误"));
  }
  if (!limited.registrationError().contains(QStringLiteral("注册次数")) ||
      !limited.registrationError().contains(QStringLiteral("429")) ||
      limited.hasToken() ||
      std::filesystem::exists(limit_paths.device_token_file())) {
    return fail(QStringLiteral("注册 429 错误信息或 token 文件不符合预期：") +
                limited.registrationError());
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("registration_limited"), false}})) {
    return 1;
  }
  QTextStream(stdout) << "ai-official-smoke: registration 429 handled\n";

  // Service unreachable: clear message, no crash, no token file.
  QTcpServer probe;
  if (!probe.listen(QHostAddress::LocalHost, 0)) {
    return fail(QStringLiteral("无法分配本机关闭端口"));
  }
  const quint16 closed_port = probe.serverPort();
  probe.close();
  const QString closed_base =
      QStringLiteral("http://127.0.0.1:%1/v1").arg(closed_port);
  const ft::ai::Paths offline_paths = ft::ai::Paths::for_data_dir(
      std::filesystem::path((data_dir + QStringLiteral("/unreachable")).toStdString()));
  ft::gui::OfficialClient offline(offline_paths, closed_base);
  offline.refreshAll();
  if (!wait_until(
          [&] {
            return !offline.busy() && !offline.registrationError().isEmpty();
          },
          10000)) {
    return fail(QStringLiteral("服务不可达时没有明确错误"));
  }
  if (!offline.registrationError().contains(QStringLiteral("无法连接流光限额服务")) ||
      offline.hasToken() ||
      std::filesystem::exists(offline_paths.device_token_file())) {
    return fail(QStringLiteral("服务不可达错误信息不符合预期：") +
                offline.registrationError());
  }
  QTextStream(stdout) << "ai-official-smoke: unreachable service handled\n";

  QTextStream(stdout) << "ai-official-smoke: MOCK PASSED\n";
  return 0;
}

int run_probe(const QString& base_url, const QString& data_dir,
              bool start_github) {
  const QString origin = qtext(ft::ai::official_origin(base_url.toStdString()));
  const ft::ai::Paths paths =
      ft::ai::Paths::for_data_dir(std::filesystem::path(data_dir.toStdString()));
  ft::gui::OfficialClient client(paths, base_url);
  QTextStream out(stdout);
  out << "ai-official-probe: origin=" << origin << '\n';
  out << "ai-official-probe: registered_before="
      << (client.hasToken() ? "yes" : "no") << '\n';

  client.refreshAll();
  if (!wait_until(
          [&] {
            return !client.registering() &&
                   (client.hasToken() || !client.registrationError().isEmpty());
          },
          20000)) {
    return fail(QStringLiteral("真实服务注册超时"));
  }
  if (!client.registrationError().isEmpty()) {
    out << "ai-official-probe: registration_error="
        << client.registrationError() << '\n';
  }
  if (!wait_until(
          [&] {
            return (!client.fetchingModels() &&
                    (!client.models().isEmpty() ||
                     !client.modelsError().isEmpty())) &&
                   (!client.fetchingMe() &&
                    (client.hasMe() || !client.meError().isEmpty()));
          },
          20000)) {
    return fail(QStringLiteral("真实服务模型/额度请求超时"));
  }
  out << "ai-official-probe: registered=" << (client.hasToken() ? "yes" : "no")
      << " device_id=" << client.deviceId() << '\n';
  out << "ai-official-probe: models=" << client.models().join(',') << '\n';
  out << "ai-official-probe: models_error=" << client.modelsError() << '\n';
  out << "ai-official-probe: quota=";
  if (client.hasMe()) {
    out << qtext(ft::ai::quota_summary(client.me()));
  }
  out << '\n';
  out << "ai-official-probe: account=";
  if (client.hasMe()) {
    out << qtext(ft::ai::account_summary(client.me()));
  }
  out << '\n';
  out << "ai-official-probe: me_error=" << client.meError() << '\n';

  if (start_github) {
    client.startGithubLogin();
    if (!wait_until(
            [&] {
              return (client.githubActive() &&
                      !client.githubUserCode().isEmpty()) ||
                     (!client.githubBusy() && !client.githubError().isEmpty());
            },
            15000)) {
      return fail(QStringLiteral("真实服务 GitHub start 超时"));
    }
    out << "ai-official-probe: github_user_code=" << client.githubUserCode()
        << " verification_uri=" << client.githubVerificationUri() << '\n';
    out << "ai-official-probe: github_status=" << client.githubStatus() << '\n';
    out << "ai-official-probe: github_error=" << client.githubError() << '\n';
    if (client.githubActive()) {
      client.cancelGithubLogin();
    }
  }
  const bool ok = client.modelsError().isEmpty() && client.meError().isEmpty() &&
                  client.hasMe();
  out << "ai-official-probe: " << (ok ? "PASSED" : "FAILED") << '\n';
  return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  QString base_url;
  QString data_dir;
  QString mode = QStringLiteral("mock");
  bool start_github = false;
  const QStringList arguments = application.arguments();
  for (qsizetype index = 1; index < arguments.size(); ++index) {
    const QString& argument = arguments.at(index);
    if (argument == QStringLiteral("--base-url") && index + 1 < arguments.size()) {
      base_url = arguments.at(++index);
    } else if (argument == QStringLiteral("--data-dir") &&
               index + 1 < arguments.size()) {
      data_dir = arguments.at(++index);
    } else if (argument == QStringLiteral("--mode") &&
               index + 1 < arguments.size()) {
      mode = arguments.at(++index);
    } else if (argument == QStringLiteral("--start-github")) {
      start_github = true;
    }
  }
  if (base_url.isEmpty() || data_dir.isEmpty()) {
    return fail(QStringLiteral("用法：ft_ai_official_smoke --base-url URL "
                               "--data-dir DIR [--mode mock|probe] "
                               "[--start-github]"));
  }
  if (mode == QStringLiteral("probe")) {
    return run_probe(base_url, data_dir, start_github);
  }
  if (mode != QStringLiteral("mock")) {
    return fail(QStringLiteral("未知模式：") + mode);
  }
  return run_mock(base_url, data_dir);
}
