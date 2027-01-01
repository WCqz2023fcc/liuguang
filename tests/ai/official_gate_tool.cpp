#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTextStream>
#include <QThread>
#include <QUrl>

#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>

#include "ai/ai_official.h"
#include "ai/ai_paths.h"
#include "ai/ai_settings.h"
#include "gui/ai_controller.h"

namespace {

struct HttpResponse {
  int status = 0;
  QByteArray body;
};

int fail(const QString& message) {
  QTextStream(stderr) << "ai-official-gate: " << message << '\n';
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
                          const QByteArray& verb, const QByteArray& payload) {
  QNetworkRequest request{url};
  request.setRawHeader("Accept", "application/json");
  request.setRawHeader("User-Agent", "Liuguang-AI-Test");
  QNetworkReply* reply = nullptr;
  if (verb == "POST") {
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    reply = network.post(request, payload);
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
  reply->deleteLater();
  return response;
}

bool set_control(QNetworkAccessManager& network, const QString& origin,
                 const QJsonObject& state) {
  const QUrl url(origin + QStringLiteral("/__mock/state"));
  const HttpResponse response = http_request(
      network, url, "POST", QJsonDocument(state).toJson(QJsonDocument::Compact));
  if (response.status != 200) {
    fail(QStringLiteral("mock 控制请求失败（HTTP %1）：%2")
             .arg(response.status)
             .arg(QString::fromUtf8(response.body)));
    return false;
  }
  return true;
}

int mock_count(QNetworkAccessManager& network, const QString& origin,
               const QString& path) {
  const QUrl url(origin + QStringLiteral("/__mock/stats"));
  const HttpResponse response = http_request(network, url, "GET", {});
  if (response.status != 200) {
    fail(QStringLiteral("mock 统计请求失败（HTTP %1）").arg(response.status));
    return -1;
  }
  const QJsonDocument document = QJsonDocument::fromJson(response.body);
  if (!document.isObject()) {
    fail(QStringLiteral("mock 统计响应不是 JSON 对象"));
    return -1;
  }
  return document.object()
      .value(QStringLiteral("counts"))
      .toObject()
      .value(path)
      .toInt();
}

QString qtext(const std::string& value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

bool write_empty_file(const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error) {
    return false;
  }
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  return static_cast<bool>(stream);
}

int run_gate(const QString& base_url, const QString& data_dir) {
  const QString origin = qtext(ft::ai::official_origin(base_url.toStdString()));
  qputenv("LIUGUANG_DATA_DIR", data_dir.toUtf8());
  qputenv("LIUGUANG_OFFICIAL_BASE_URL", base_url.toUtf8());

  const ft::ai::Paths paths =
      ft::ai::Paths::for_data_dir(std::filesystem::path(data_dir.toStdString()));
  ft::ai::Settings settings;
  settings.enabled = true;
  settings.api_source = ft::ai::ApiSource::OfficialQuota;
  settings.model = "deepseek-flash";
  settings.prompt_plugin_enabled = true;
  if (const ft::ai::SettingsSaveResult saved =
          ft::ai::save_settings(paths, settings, std::nullopt);
      !saved.ok) {
    return fail(QStringLiteral("无法写入官方来源测试设置：") + qtext(saved.error));
  }
  if (!write_empty_file(paths.runtime_node()) ||
      !write_empty_file(paths.runtime_dsh_bin())) {
    return fail(QStringLiteral("无法创建假 AI 运行时文件"));
  }

  QNetworkAccessManager control;
  if (!set_control(control, origin,
                   QJsonObject{{QStringLiteral("github_bound"), false},
                               {QStringLiteral("github_configured"), true},
                               {QStringLiteral("upstream_configured"), true},
                               {QStringLiteral("models_rate_limited"), false},
                               {QStringLiteral("me_rate_limited"), false},
                               {QStringLiteral("chat_rate_limited"), false},
                               {QStringLiteral("registration_limited"), false},
                               {QStringLiteral("github_polls_to_bind"), 1},
                               {QStringLiteral("github_retry_after"), 1},
                               {QStringLiteral("clear_flows"), true}})) {
    return 1;
  }

  ft::gui::AiController controller;
  if (!wait_until(
          [&] {
            return !controller.officialBusy() &&
                   (controller.officialRegistered() ||
                    !controller.officialRegistrationError().isEmpty());
          },
          10000)) {
    return fail(QStringLiteral("官方设备注册超时"));
  }
  if (!controller.officialRegistrationError().isEmpty()) {
    return fail(QStringLiteral("官方设备注册失败：") +
                controller.officialRegistrationError());
  }
  if (!wait_until(
          [&] {
            return controller.officialAccountSummary().length() > 0 ||
                   !controller.officialMeError().isEmpty();
          },
          10000)) {
    return fail(QStringLiteral("读取 /api/me 超时"));
  }
  if (!controller.officialMeError().isEmpty()) {
    return fail(QStringLiteral("/api/me 读取失败：") + controller.officialMeError());
  }
  const QString login_prompt = controller.officialLoginPrompt();
  if (login_prompt !=
      QStringLiteral("每日使用需先登录：AI 设置 → 账号与额度 → GitHub 登录；没有 GitHub 请联系作者开号")) {
    return fail(QStringLiteral("登录提示文案不符合预期：") + login_prompt);
  }
  if (controller.officialAccountBound() || controller.canSend() ||
      !controller.officialSendBlocked() ||
      controller.officialSendBlockReason() != login_prompt) {
    return fail(QStringLiteral("未绑定账号时没有禁用发送或提示不正确：") +
                controller.officialSendBlockReason());
  }

  const int blocked_chat_count =
      mock_count(control, origin, QStringLiteral("/v1/chat/completions"));
  controller.sendMessage(QStringLiteral("unbound chat must not be sent"));
  QCoreApplication::processEvents();
  if (!controller.errorMessage().contains(login_prompt)) {
    return fail(QStringLiteral("未绑定时发送没有给出登录提示：") +
                controller.errorMessage());
  }
  if (mock_count(control, origin, QStringLiteral("/v1/chat/completions")) !=
      blocked_chat_count) {
    return fail(QStringLiteral("未绑定账号时客户端仍向官方聊天接口发送请求"));
  }
  QTextStream(stdout)
      << "ai-official-gate: unbound account blocks chat with login guidance\n";

  controller.startGithubLogin();
  if (!wait_until(
          [&] {
            return controller.officialAccountBound() ||
                   !controller.githubError().isEmpty();
          },
          12000)) {
    return fail(QStringLiteral("GitHub 登录绑定超时"));
  }
  if (!controller.githubError().isEmpty()) {
    return fail(QStringLiteral("GitHub 登录失败：") + controller.githubError());
  }
  if (!controller.canSend() || controller.officialSendBlocked()) {
    return fail(QStringLiteral("GitHub 登录成功后没有自动解除发送禁用"));
  }
  const QString quota = controller.officialQuotaSummary();
  if (!quota.contains(QStringLiteral("账号额度")) ||
      !quota.contains(QStringLiteral("剩余")) ||
      !quota.contains(QStringLiteral("1000000")) ||
      !controller.officialAccountSummary().contains(QStringLiteral("octocat"))) {
    return fail(QStringLiteral("登录后未显示账号额度/剩余量：") + quota);
  }
  QTextStream(stdout) << "ai-official-gate: GitHub login unlocks chat; quota="
                      << quota << '\n';

  if (!set_control(control, origin,
                   QJsonObject{{QStringLiteral("me_rate_limited"), true}})) {
    return 1;
  }
  controller.refreshOfficial();
  if (!wait_until(
          [&] {
            return !controller.officialBusy() &&
                   !controller.officialMeError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("/api/me 429 没有返回明确错误"));
  }
  if (!controller.officialMeError().contains(QStringLiteral("429")) ||
      !controller.officialMeError().contains(QStringLiteral("今日账号额度已用完")) ||
      !controller.officialMeError().contains(QStringLiteral("请等待额度重置后重试"))) {
    return fail(QStringLiteral("/api/me 429 引导不符合预期：") +
                controller.officialMeError());
  }
  if (!set_control(control, origin,
                   QJsonObject{{QStringLiteral("me_rate_limited"), false}})) {
    return 1;
  }
  controller.refreshOfficial();
  if (!wait_until(
          [&] {
            return !controller.officialBusy() &&
                   controller.officialMeError().isEmpty() &&
                   controller.officialAccountBound();
          },
          5000)) {
    return fail(QStringLiteral("429 后刷新 /api/me 未恢复"));
  }
  QTextStream(stdout) << "ai-official-gate: 429 surfaces quota guidance\n";

  controller.unbindGithub();
  if (!wait_until(
          [&] {
            return !controller.officialBusy() &&
                   !controller.officialAccountBound() &&
                   controller.officialAccountSummary().length() > 0;
          },
          5000)) {
    return fail(QStringLiteral("GitHub 解绑后未刷新账号状态"));
  }
  if (controller.canSend() || !controller.officialSendBlocked() ||
      controller.officialSendBlockReason() != login_prompt) {
    return fail(QStringLiteral("GitHub 解绑后没有重新禁用发送：") +
                controller.officialSendBlockReason());
  }
  const int after_unbind_chat_count =
      mock_count(control, origin, QStringLiteral("/v1/chat/completions"));
  controller.sendMessage(QStringLiteral("unbound after unbind must not be sent"));
  QCoreApplication::processEvents();
  if (!controller.errorMessage().contains(login_prompt) ||
      mock_count(control, origin, QStringLiteral("/v1/chat/completions")) !=
          after_unbind_chat_count) {
    return fail(QStringLiteral("解绑后发送未被重新禁止"));
  }
  QTextStream(stdout)
      << "ai-official-gate: unbind re-blocks chat with login guidance\n";

  if (!set_control(control, origin,
                   QJsonObject{{QStringLiteral("invalidate_tokens"), true}})) {
    return 1;
  }
  controller.refreshOfficial();
  if (!wait_until(
          [&] {
            return !controller.officialBusy() && controller.officialTokenInvalid() &&
                   !controller.officialMeError().isEmpty();
          },
          5000)) {
    return fail(QStringLiteral("401 后没有标记设备令牌失效"));
  }
  if (controller.canSend() || !controller.officialSendBlocked() ||
      !controller.officialSendBlockReason().contains(QStringLiteral("401")) ||
      !controller.officialSendBlockReason().contains(QStringLiteral("重新注册")) ||
      !controller.officialSendBlockReason().contains(QStringLiteral("每日使用需先登录"))) {
    return fail(QStringLiteral("401 引导不符合预期：") +
                controller.officialSendBlockReason());
  }
  QTextStream(stdout) << "ai-official-gate: 401 surfaces re-register guidance\n";
  QTextStream(stdout) << "ai-official-gate: PASSED\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  QString base_url;
  QString data_dir;
  const QStringList arguments = application.arguments();
  for (qsizetype index = 1; index < arguments.size(); ++index) {
    const QString& argument = arguments.at(index);
    if (argument == QStringLiteral("--base-url") && index + 1 < arguments.size()) {
      base_url = arguments.at(++index);
    } else if (argument == QStringLiteral("--data-dir") &&
               index + 1 < arguments.size()) {
      data_dir = arguments.at(++index);
    }
  }
  if (base_url.isEmpty() || data_dir.isEmpty()) {
    return fail(QStringLiteral("用法：ft_ai_official_gate_smoke --base-url URL "
                               "--data-dir DIR"));
  }
  return run_gate(base_url, data_dir);
}
