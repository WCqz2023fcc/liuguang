#include "gui/ai_official_client.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "ai/ai_models.h"
#include "ai/ai_share.h"
#include "platform/host.h"

namespace ft::gui {
namespace {

constexpr qsizetype kMaxOfficialModelListBytes = 4 * 1024 * 1024;
constexpr int kOfficialRequestTimeoutMs = 20000;
constexpr int kShareRequestTimeoutMs = 60000;

QString qtext(const std::string& value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

std::string bytes(const QString& value) { return value.toUtf8().toStdString(); }

QString github_wait_status(long long seconds) {
  return QStringLiteral("等待在 GitHub 输入验证码，每 %1 秒检查一次").arg(seconds);
}

}  // namespace

OfficialClient::OfficialClient(const ft::ai::Paths& paths, QString base_url,
                               QObject* parent)
    : QObject(parent), paths_(paths) {
  base_url_ = base_url.trimmed();
  if (base_url_.isEmpty()) {
    base_url_ = qtext(ft::ai::official_base_url());
  }
  while (base_url_.endsWith(QLatin1Char('/'))) {
    base_url_.chop(1);
  }
  token_ = qtext(ft::ai::read_device_token(paths_));
  network_ = new QNetworkAccessManager(this);
}

OfficialClient::~OfficialClient() = default;

QNetworkRequest OfficialClient::make_request(const QString& url, bool authorized) const {
  QNetworkRequest request{QUrl(url)};
  request.setRawHeader("Accept", "application/json");
  request.setRawHeader("User-Agent", "Liuguang-AI");
  if (authorized && !token_.isEmpty()) {
    request.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
  }
  return request;
}

QNetworkRequest OfficialClient::make_share_request(
    const QString& url, bool authorized, const QByteArray& content_type) const {
  QNetworkRequest request = make_request(url, authorized);
  if (!content_type.isEmpty()) {
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QString::fromLatin1(content_type));
  }
  return request;
}

QString OfficialClient::endpoint(std::string_view path) const {
  return qtext(ft::ai::official_api_endpoint(bytes(base_url_), path));
}

QString OfficialClient::reply_error(QNetworkReply* reply, int status,
                                    const QByteArray& body) {
  if (reply != nullptr && reply->property("liuguang-timeout").toBool()) {
    return QStringLiteral("请求流光限额服务超时，请检查网络后重试");
  }
  std::optional<long long> retry_after;
  const QByteArray header = reply != nullptr ? reply->rawHeader("Retry-After") : QByteArray();
  if (!header.trimmed().isEmpty()) {
    bool ok = false;
    const long long seconds = header.trimmed().toLongLong(&ok);
    if (ok && seconds >= 0) {
      retry_after = seconds;
    }
  }
  const ft::ai::ApiError api_error =
      ft::ai::parse_api_error(status, body.toStdString(), retry_after);
  if (ft::ai::is_token_invalid(api_error)) {
    token_invalid_ = true;
    has_me_ = false;
  }
  std::string network_error;
  if (status == 0 && reply != nullptr) {
    network_error = bytes(reply->errorString());
  }
  return qtext(ft::ai::describe_api_error(api_error, network_error));
}

void OfficialClient::arm_timeout(QNetworkReply* reply, int timeout_ms) {
  QTimer::singleShot(timeout_ms, reply, [reply] {
    if (reply != nullptr && reply->isRunning()) {
      reply->setProperty("liuguang-timeout", true);
      reply->abort();
    }
  });
}

void OfficialClient::abort_reply(QPointer<QNetworkReply>& reply) {
  if (reply.isNull()) {
    return;
  }
  QNetworkReply* raw = reply.data();
  reply = nullptr;
  disconnect(raw, nullptr, this, nullptr);
  raw->abort();
  raw->deleteLater();
}

void OfficialClient::abort_github_reply() {
  abort_reply(github_reply_);
  github_busy_ = false;
}

void OfficialClient::clear_github_flow() {
  github_flow_id_.clear();
  github_user_code_.clear();
  github_verification_uri_.clear();
  github_active_ = false;
}

void OfficialClient::fail_pending_after_registration_error(const QString& error) {
  if (want_models_) {
    want_models_ = false;
    models_error_ = error;
    emit modelsFinished(false, error);
  }
  if (want_me_) {
    want_me_ = false;
    me_error_ = error;
    emit meFinished(false, error);
  }
  if (want_github_) {
    want_github_ = false;
    github_active_ = false;
    github_busy_ = false;
    github_error_ = error;
    github_status_ = QStringLiteral("GitHub 登录未开始");
    clear_github_flow();
    emit githubChanged();
  }
  if (want_share_ || share_busy_) {
    want_share_ = false;
    finish_share(false, error, {});
  }
}

void OfficialClient::start_pending() {
  if (token_invalid_) {
    const QString error =
        QStringLiteral("官方设备令牌已失效，请在 AI 助手设置面板的“账号与额度”中重新注册设备");
    if (want_models_ || fetching_models_) {
      want_models_ = false;
      fetching_models_ = false;
      models_error_ = error;
      emit modelsFinished(false, error);
    }
    if (want_me_ || fetching_me_) {
      want_me_ = false;
      fetching_me_ = false;
      me_error_ = error;
      emit meFinished(false, error);
    }
    if (want_github_ || github_active_ || github_busy_) {
      want_github_ = false;
      abort_github_reply();
      github_active_ = false;
      github_error_ = error;
      github_status_ = QStringLiteral("GitHub 登录未开始");
      clear_github_flow();
      emit githubChanged();
    }
    if (want_share_ || share_busy_) {
      want_share_ = false;
      finish_share(false, error, {});
    }
    emit stateChanged();
    return;
  }
  if (token_.isEmpty()) {
    if (!registering_ && register_reply_.isNull()) {
      start_registration();
    }
    return;
  }
  if (want_models_ && !fetching_models_ && models_reply_.isNull()) {
    want_models_ = false;
    request_models();
  }
  if (want_me_ && !fetching_me_ && me_reply_.isNull()) {
    want_me_ = false;
    request_me();
  }
  if (want_github_ && !github_busy_ && !github_active_ && github_reply_.isNull()) {
    want_github_ = false;
    request_github_start();
  }
  if (want_share_ && share_reply_.isNull()) {
    want_share_ = false;
    dispatch_share_request();
  }
}

void OfficialClient::refreshAll() {
  want_models_ = true;
  want_me_ = true;
  start_pending();
}

void OfficialClient::ensureRegistered() {
  if (token_invalid_) {
    emit registrationFinished(
        false, QStringLiteral("官方设备令牌已失效，请在 AI 助手设置面板的“账号与额度”中重新注册设备"));
    return;
  }
  if (!token_.isEmpty()) {
    emit registrationFinished(true, {});
    return;
  }
  if (!registering_ && register_reply_.isNull()) {
    start_registration();
  }
}

void OfficialClient::fetchModels() {
  want_models_ = true;
  start_pending();
}

void OfficialClient::fetchMe() {
  want_me_ = true;
  start_pending();
}

void OfficialClient::start_registration() {
  if (registering_ || !register_reply_.isNull()) {
    return;
  }
  registering_ = true;
  registration_error_.clear();
  emit stateChanged();

  const QNetworkRequest request =
      make_request(endpoint("/api/device/register"), false);
  QNetworkReply* reply = network_->post(request, QByteArray());
  register_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (register_reply_ != reply) {
      return;
    }
    register_reply_ = nullptr;
    registering_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    const bool timed_out = reply->property("liuguang-timeout").toBool();

    QString error;
    if (timed_out) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    if (error.isEmpty()) {
      const ft::ai::RegisterResult parsed =
          ft::ai::parse_register_response(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("设备注册失败：") + qtext(parsed.error);
      } else {
        const ft::ai::TokenSaveResult saved =
            ft::ai::write_device_token(paths_, parsed.token);
        if (!saved.ok) {
          error = QStringLiteral("无法安全保存官方设备令牌：") + qtext(saved.error);
        } else {
          token_ = qtext(parsed.token);
          device_id_ = qtext(parsed.device_id);
          token_invalid_ = false;
          registration_error_.clear();
          emit registrationFinished(true, {});
          emit stateChanged();
        }
      }
    }
    if (!error.isEmpty()) {
      registration_error_ = error;
      emit registrationFinished(false, error);
      fail_pending_after_registration_error(error);
      emit stateChanged();
      reply->deleteLater();
      return;
    }
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::request_models() {
  fetching_models_ = true;
  models_error_.clear();
  emit stateChanged();

  const QString url = qtext(ft::ai::models_endpoint(bytes(base_url_)));
  const QNetworkRequest request = make_request(url, true);
  QNetworkReply* reply = network_->get(request);
  models_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (models_reply_ != reply) {
      return;
    }
    models_reply_ = nullptr;
    fetching_models_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    } else if (body.size() > kMaxOfficialModelListBytes) {
      error = QStringLiteral("官方模型列表响应过大，已拒绝解析");
    }
    if (error.isEmpty()) {
      const ft::ai::ModelListResult parsed =
          ft::ai::parse_model_list(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("官方模型列表解析失败：") + qtext(parsed.error);
      } else {
        models_.clear();
        for (const std::string& model : parsed.models) {
          models_.append(qtext(model));
        }
        models_error_.clear();
      }
    }
    if (!error.isEmpty()) {
      models_error_ = error;
    }
    emit modelsFinished(error.isEmpty(), error);
    emit stateChanged();
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::request_me() {
  fetching_me_ = true;
  me_error_.clear();
  emit stateChanged();

  const QNetworkRequest request = make_request(endpoint("/api/me"), true);
  QNetworkReply* reply = network_->get(request);
  me_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (me_reply_ != reply) {
      return;
    }
    me_reply_ = nullptr;
    fetching_me_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    if (error.isEmpty()) {
      const ft::ai::MeResult parsed =
          ft::ai::parse_me_response(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("官方额度解析失败：") + qtext(parsed.error);
      } else {
        me_ = parsed.me;
        has_me_ = true;
        if (!me_.device_id.empty()) {
          device_id_ = qtext(me_.device_id);
        }
        me_error_.clear();
      }
    }
    if (!error.isEmpty()) {
      me_error_ = error;
    }
    emit meFinished(error.isEmpty(), error);
    emit stateChanged();
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::reregister() {
  abort_reply(register_reply_);
  abort_reply(models_reply_);
  abort_reply(me_reply_);
  if (share_busy_ || want_share_) {
    abort_reply(share_reply_);
    finish_share(false, QStringLiteral("设备已重新注册，云端分享请求已取消"), {});
  }
  ++github_poll_generation_;
  abort_github_reply();
  registering_ = false;
  fetching_models_ = false;
  fetching_me_ = false;
  want_models_ = false;
  want_me_ = false;
  want_github_ = false;
  github_active_ = false;
  github_busy_ = false;
  github_error_.clear();
  github_status_.clear();
  clear_github_flow();

  const ft::ai::TokenSaveResult removed =
      ft::ai::remove_device_token(paths_);
  if (!removed.ok) {
    registration_error_ = qtext(removed.error);
    emit registrationFinished(false, registration_error_);
    emit stateChanged();
    return;
  }
  token_.clear();
  device_id_.clear();
  token_invalid_ = false;
  registration_error_.clear();
  models_.clear();
  models_error_.clear();
  has_me_ = false;
  me_ = {};
  me_error_.clear();
  want_models_ = true;
  want_me_ = true;
  emit stateChanged();
  start_pending();
}

void OfficialClient::startGithubLogin() {
  if (github_active_ || github_busy_ || !github_reply_.isNull()) {
    return;
  }
  github_error_.clear();
  github_status_ = QStringLiteral("准备 GitHub 登录…");
  want_github_ = true;
  emit githubChanged();
  start_pending();
}

void OfficialClient::request_github_start() {
  if (github_busy_ || github_active_ || !github_reply_.isNull()) {
    return;
  }
  github_busy_ = true;
  github_error_.clear();
  github_status_ = QStringLiteral("正在获取 GitHub 验证码…");
  emit githubChanged();
  emit stateChanged();

  QNetworkRequest request = make_request(endpoint("/api/account/github/start"), true);
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  QNetworkReply* reply = network_->post(request, QByteArray());
  github_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (github_reply_ != reply) {
      return;
    }
    github_reply_ = nullptr;
    github_busy_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    ft::ai::GithubLoginInfo login;
    if (error.isEmpty()) {
      const ft::ai::GithubResult parsed =
          ft::ai::parse_github_response(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("GitHub 登录响应解析失败：") + qtext(parsed.error);
      } else if (parsed.login.status != "pending") {
        error = QStringLiteral("GitHub 登录返回了意外状态：") +
                qtext(parsed.login.status);
      } else {
        login = parsed.login;
      }
    }
    if (!error.isEmpty()) {
      github_active_ = false;
      github_error_ = error;
      github_status_ = QStringLiteral("GitHub 登录未开始");
      clear_github_flow();
      emit githubChanged();
      emit stateChanged();
    } else {
      github_flow_id_ = qtext(login.flow_id);
      github_user_code_ = qtext(login.user_code);
      github_verification_uri_ = qtext(login.verification_uri);
      github_active_ = true;
      github_error_.clear();
      github_retry_after_seconds_ =
          login.retry_after > 0 ? login.retry_after
                                : (login.interval > 0 ? login.interval : 5);
      github_status_ = github_wait_status(github_retry_after_seconds_);
      emit githubChanged();
      emit stateChanged();
      schedule_github_poll();
    }
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::request_github_poll() {
  if (!github_active_ || github_busy_ || !github_reply_.isNull()) {
    return;
  }
  github_busy_ = true;
  github_status_ = QStringLiteral("正在检查 GitHub 登录状态…");
  emit githubChanged();
  emit stateChanged();

  QNetworkRequest request = make_request(endpoint("/api/account/github/poll"), true);
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  QJsonObject object;
  object.insert(QStringLiteral("flow_id"), github_flow_id_);
  QNetworkReply* reply = network_->post(
      request, QJsonDocument(object).toJson(QJsonDocument::Compact));
  github_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (github_reply_ != reply) {
      return;
    }
    github_reply_ = nullptr;
    github_busy_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    ft::ai::GithubLoginInfo login;
    if (error.isEmpty()) {
      const ft::ai::GithubResult parsed =
          ft::ai::parse_github_response(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("GitHub 登录响应解析失败：") + qtext(parsed.error);
      } else {
        login = parsed.login;
      }
    }
    if (!error.isEmpty()) {
      ++github_poll_generation_;
      github_active_ = false;
      github_error_ = error;
      github_status_ = QStringLiteral("GitHub 登录未完成");
      clear_github_flow();
      emit githubChanged();
      emit stateChanged();
    } else if (login.status == "pending") {
      github_flow_id_ = qtext(login.flow_id);
      github_user_code_ = qtext(login.user_code);
      github_verification_uri_ = qtext(login.verification_uri);
      github_active_ = true;
      github_error_.clear();
      github_retry_after_seconds_ =
          login.retry_after > 0 ? login.retry_after
                                : (login.interval > 0 ? login.interval : 5);
      github_status_ = github_wait_status(github_retry_after_seconds_);
      emit githubChanged();
      emit stateChanged();
      schedule_github_poll();
    } else if (login.status == "bound") {
      ++github_poll_generation_;
      github_active_ = false;
      github_error_.clear();
      github_status_ = QStringLiteral("GitHub 已绑定");
      if (!login.account.login.empty()) {
        github_status_ += QStringLiteral("：") + qtext(login.account.login);
      }
      clear_github_flow();
      github_active_ = false;
      emit githubChanged();
      emit stateChanged();
      fetchMe();
    } else {
      ++github_poll_generation_;
      github_active_ = false;
      github_error_ = QStringLiteral("GitHub 登录返回了意外状态");
      github_status_ = QStringLiteral("GitHub 登录未完成");
      clear_github_flow();
      emit githubChanged();
      emit stateChanged();
    }
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::schedule_github_poll() {
  if (!github_active_) {
    return;
  }
  const quint64 generation = ++github_poll_generation_;
  const long long seconds =
      std::clamp(github_retry_after_seconds_, static_cast<long long>(1),
                 static_cast<long long>(3600));
  QTimer::singleShot(static_cast<int>(seconds * 1000), this, [this, generation] {
    if (generation != github_poll_generation_ || !github_active_) {
      return;
    }
    request_github_poll();
  });
}

void OfficialClient::cancelGithubLogin() {
  ++github_poll_generation_;
  abort_github_reply();
  clear_github_flow();
  github_error_.clear();
  github_status_ = QStringLiteral("已取消 GitHub 登录");
  emit githubChanged();
  emit stateChanged();
}

void OfficialClient::unbindGithub() {
  if (github_busy_ || !github_reply_.isNull()) {
    return;
  }
  if (token_invalid_) {
    github_error_ =
        QStringLiteral("官方设备令牌已失效，请在 AI 助手设置面板的“账号与额度”中重新注册设备");
    emit githubChanged();
    return;
  }
  if (token_.isEmpty()) {
    github_error_ = QStringLiteral("官方设备尚未注册");
    emit githubChanged();
    return;
  }
  ++github_poll_generation_;
  github_active_ = false;
  github_busy_ = true;
  github_error_.clear();
  github_status_ = QStringLiteral("正在解除 GitHub 绑定…");
  clear_github_flow();
  emit githubChanged();
  emit stateChanged();

  const QNetworkRequest request =
      make_request(endpoint("/api/account/github"), true);
  QNetworkReply* reply = network_->deleteResource(request);
  github_reply_ = reply;
  arm_timeout(reply, kOfficialRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (github_reply_ != reply) {
      return;
    }
    github_reply_ = nullptr;
    github_busy_ = false;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    if (error.isEmpty()) {
      const ft::ai::GithubResult parsed =
          ft::ai::parse_github_response(body.toStdString());
      if (!parsed.ok) {
        error = QStringLiteral("解除 GitHub 绑定响应解析失败：") +
                qtext(parsed.error);
      } else if (has_me_) {
        me_.account = parsed.login.account;
      }
    }
    if (!error.isEmpty()) {
      github_error_ = error;
      github_status_ = QStringLiteral("解除 GitHub 绑定失败");
      emit githubChanged();
      emit stateChanged();
    } else {
      github_error_.clear();
      github_status_ = QStringLiteral("已解除 GitHub 绑定");
      emit githubChanged();
      emit stateChanged();
      fetchMe();
    }
    reply->deleteLater();
    start_pending();
  });
}

void OfficialClient::uploadRecipeShare(const QString& recipe_json) {
  begin_share_operation(QStringLiteral("upload_recipe"), recipe_json, {});
}

void OfficialClient::listRecipeShares() {
  begin_share_operation(QStringLiteral("list_recipes"), {}, {});
}

void OfficialClient::fetchSharedRecipe(const QString& share_code) {
  begin_share_operation(QStringLiteral("fetch_recipe"), share_code.trimmed(), {});
}

void OfficialClient::deleteRecipeShare(const QString& share_code) {
  begin_share_operation(QStringLiteral("delete_recipe"), share_code.trimmed(), {});
}

void OfficialClient::uploadDiagnosticShare(const QString& zip_path) {
  begin_share_operation(QStringLiteral("upload_diagnostics"), zip_path, {});
}

void OfficialClient::fetchDiagnosticShare(const QString& receipt_code,
                                          const QString& save_path) {
  begin_share_operation(QStringLiteral("fetch_diagnostics"), receipt_code.trimmed(),
                        save_path);
}

void OfficialClient::begin_share_operation(const QString& operation, const QString& arg,
                                           const QString& save_path) {
  if (share_busy_ || !share_reply_.isNull()) {
    emit shareOperationFinished(
        operation, false, QStringLiteral("已有云端分享请求正在处理，请稍候再试"), {});
    return;
  }
  const bool authorized = operation != QLatin1String("fetch_recipe") &&
                          operation != QLatin1String("fetch_diagnostics");
  if (operation == QLatin1String("upload_recipe")) {
    if (arg.toUtf8().size() > static_cast<qsizetype>(ft::ai::kMaxRecipeShareBytes)) {
      emit shareOperationFinished(
          operation, false, QStringLiteral("配方内容超过 256 KiB 分享上限"), {});
      return;
    }
  } else if (operation == QLatin1String("fetch_recipe") ||
             operation == QLatin1String("delete_recipe")) {
    if (!ft::ai::valid_share_code(bytes(arg))) {
      emit shareOperationFinished(
          operation, false,
          QStringLiteral("分享码格式无效（应为 rc_ 加 22 位字符）"), {});
      return;
    }
  } else if (operation == QLatin1String("fetch_diagnostics")) {
    if (!ft::ai::valid_receipt_code(bytes(arg))) {
      emit shareOperationFinished(
          operation, false,
          QStringLiteral("回执码格式无效（应为 dg_ 加 22 位字符）"), {});
      return;
    }
    if (save_path.trimmed().isEmpty()) {
      emit shareOperationFinished(operation, false,
                                  QStringLiteral("请选择诊断包保存位置"), {});
      return;
    }
  } else if (operation == QLatin1String("upload_diagnostics")) {
    const ft::ai::DiagnosticUploadBody body = ft::ai::read_diagnostic_upload(
        platform::path_from_utf8(bytes(arg)));
    if (!body.ok) {
      emit shareOperationFinished(operation, false, qtext(body.error), {});
      return;
    }
    pending_share_body_ = QByteArray::fromStdString(body.data);
  } else if (operation != QLatin1String("list_recipes")) {
    emit shareOperationFinished(operation, false, QStringLiteral("未知的云端分享操作"), {});
    return;
  }

  share_busy_ = true;
  share_operation_ = operation;
  pending_share_operation_ = operation;
  pending_share_arg_ = arg;
  pending_share_save_path_ = save_path;
  emit stateChanged();

  if (authorized) {
    if (token_invalid_) {
      finish_share(false,
                   QStringLiteral("官方设备令牌已失效，请在 AI 助手设置面板的“账号与额度”中重新注册设备；") +
                       qtext(ft::ai::kOfficialLoginRequiredMessage),
                   {});
      return;
    }
    if (token_.isEmpty()) {
      want_share_ = true;
      start_pending();
      return;
    }
  }
  dispatch_share_request();
}

void OfficialClient::dispatch_share_request() {
  const QString op = pending_share_operation_;
  if (op.isEmpty() || !share_reply_.isNull()) {
    return;
  }
  QNetworkRequest request;
  QNetworkReply* reply = nullptr;
  if (op == QLatin1String("upload_recipe")) {
    request = make_share_request(endpoint("/api/recipes"), true, "application/json");
    reply = network_->post(request, pending_share_arg_.toUtf8());
  } else if (op == QLatin1String("list_recipes")) {
    request = make_share_request(endpoint("/api/recipes"), true, "application/json");
    reply = network_->get(request);
  } else if (op == QLatin1String("fetch_recipe")) {
    request = make_share_request(
        endpoint("/api/recipes/" + bytes(pending_share_arg_)), false,
        "application/json");
    reply = network_->get(request);
  } else if (op == QLatin1String("delete_recipe")) {
    request = make_share_request(
        endpoint("/api/recipes/" + bytes(pending_share_arg_)), true,
        "application/json");
    reply = network_->sendCustomRequest(request, "DELETE");
  } else if (op == QLatin1String("upload_diagnostics")) {
    request = make_share_request(endpoint("/api/diagnostics"), true, "application/zip");
    reply = network_->post(request, pending_share_body_);
  } else if (op == QLatin1String("fetch_diagnostics")) {
    request = make_share_request(
        endpoint("/api/diagnostics/" + bytes(pending_share_arg_)), false, {});
    request.setRawHeader("Accept", "application/zip, application/json");
    reply = network_->get(request);
  } else {
    finish_share(false, QStringLiteral("未知的云端分享操作"), {});
    return;
  }

  share_reply_ = reply;
  arm_timeout(reply, kShareRequestTimeoutMs);
  connect(reply, &QNetworkReply::finished, this, [this, reply, op] {
    if (share_reply_ != reply) {
      return;
    }
    share_reply_ = nullptr;
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    QString error;
    if (reply->property("liuguang-timeout").toBool()) {
      error = QStringLiteral("请求流光限额服务超时，请检查网络后重试");
    } else if (status < 200 || status >= 300) {
      error = reply_error(reply, status, body);
    }
    QVariantMap payload;
    if (error.isEmpty()) {
      if (op == QLatin1String("upload_recipe")) {
        const ft::ai::RecipeShareUpload parsed =
            ft::ai::parse_recipe_share_upload(body.toStdString());
        if (!parsed.ok) {
          error = QStringLiteral("配方分享响应解析失败：") + qtext(parsed.error);
        } else {
          payload.insert(QStringLiteral("shareCode"), qtext(parsed.share_code));
          payload.insert(QStringLiteral("name"), qtext(parsed.name));
          payload.insert(QStringLiteral("recipeId"), qtext(parsed.recipe_id));
          payload.insert(QStringLiteral("createdAt"), qtext(parsed.created_at));
          payload.insert(QStringLiteral("expiresAt"), qtext(parsed.expires_at));
          payload.insert(QStringLiteral("sizeBytes"),
                         static_cast<qlonglong>(parsed.size_bytes));
        }
      } else if (op == QLatin1String("list_recipes")) {
        const ft::ai::RecipeShareList parsed =
            ft::ai::parse_recipe_share_list(body.toStdString());
        if (!parsed.ok) {
          error = QStringLiteral("配方分享列表解析失败：") + qtext(parsed.error);
        } else {
          QVariantList items;
          for (const ft::ai::RecipeShareItem& item : parsed.items) {
            QVariantMap map;
            map.insert(QStringLiteral("shareCode"), qtext(item.share_code));
            map.insert(QStringLiteral("name"), qtext(item.name));
            map.insert(QStringLiteral("recipeId"), qtext(item.recipe_id));
            map.insert(QStringLiteral("createdAt"), qtext(item.created_at));
            map.insert(QStringLiteral("expiresAt"), qtext(item.expires_at));
            map.insert(QStringLiteral("sizeBytes"),
                       static_cast<qlonglong>(item.size_bytes));
            map.insert(QStringLiteral("fetchCount"),
                       static_cast<qlonglong>(item.fetch_count));
            map.insert(QStringLiteral("lastFetchedAt"), qtext(item.last_fetched_at));
            items.append(map);
          }
          payload.insert(QStringLiteral("items"), items);
          payload.insert(QStringLiteral("limit"), static_cast<qlonglong>(parsed.limit));
          payload.insert(QStringLiteral("maxUploadBytes"),
                         static_cast<qlonglong>(parsed.max_upload_bytes));
        }
      } else if (op == QLatin1String("fetch_recipe")) {
        const ft::ai::FetchedRecipeShare parsed =
            ft::ai::parse_fetched_recipe_share(body.toStdString());
        if (!parsed.ok) {
          error = QStringLiteral("共享配方解析失败：") + qtext(parsed.error);
        } else {
          payload.insert(QStringLiteral("shareCode"), qtext(parsed.share_code));
          payload.insert(QStringLiteral("name"), qtext(parsed.name));
          payload.insert(QStringLiteral("recipeId"), qtext(parsed.recipe_id));
          payload.insert(QStringLiteral("createdAt"), qtext(parsed.created_at));
          payload.insert(QStringLiteral("expiresAt"), qtext(parsed.expires_at));
          payload.insert(QStringLiteral("sizeBytes"),
                         static_cast<qlonglong>(parsed.size_bytes));
          payload.insert(QStringLiteral("recipeJson"), qtext(parsed.recipe.dump()));
        }
      } else if (op == QLatin1String("delete_recipe")) {
        const ft::ai::RecipeShareDelete parsed =
            ft::ai::parse_recipe_share_delete(body.toStdString());
        if (!parsed.ok) {
          error = QStringLiteral("删除配方分享响应解析失败：") + qtext(parsed.error);
        } else {
          payload.insert(QStringLiteral("deleted"), parsed.deleted);
          payload.insert(QStringLiteral("shareCode"), qtext(parsed.share_code));
          payload.insert(QStringLiteral("deletedAt"), qtext(parsed.deleted_at));
        }
      } else if (op == QLatin1String("upload_diagnostics")) {
        const ft::ai::DiagnosticShareUpload parsed =
            ft::ai::parse_diagnostic_share_upload(body.toStdString());
        if (!parsed.ok) {
          error = QStringLiteral("诊断包上传响应解析失败：") + qtext(parsed.error);
        } else {
          payload.insert(QStringLiteral("receiptCode"), qtext(parsed.receipt_code));
          payload.insert(QStringLiteral("sizeBytes"),
                         static_cast<qlonglong>(parsed.size_bytes));
          payload.insert(QStringLiteral("sha256"), qtext(parsed.sha256));
          payload.insert(QStringLiteral("createdAt"), qtext(parsed.created_at));
          payload.insert(QStringLiteral("expiresAt"), qtext(parsed.expires_at));
          payload.insert(QStringLiteral("path"), pending_share_arg_);
        }
      } else if (op == QLatin1String("fetch_diagnostics")) {
        if (body.isEmpty()) {
          error = QStringLiteral("诊断包响应为空");
        } else {
          const QString save_path = pending_share_save_path_;
          QDir().mkpath(QFileInfo(save_path).absolutePath());
          QFile file(save_path);
          if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
              file.write(body) != body.size()) {
            error = QStringLiteral("无法保存诊断包到 ") + save_path;
          } else {
            payload.insert(QStringLiteral("receiptCode"), pending_share_arg_);
            payload.insert(QStringLiteral("path"), save_path);
            payload.insert(QStringLiteral("sizeBytes"),
                           static_cast<qlonglong>(body.size()));
          }
        }
      }
    }
    reply->deleteLater();
    if (!error.isEmpty()) {
      finish_share(false, error, {});
      return;
    }
    finish_share(true, {}, payload);
  });
}

void OfficialClient::finish_share(bool ok, const QString& error,
                                  const QVariantMap& payload) {
  const QString op =
      share_operation_.isEmpty() ? pending_share_operation_ : share_operation_;
  share_busy_ = false;
  share_operation_.clear();
  want_share_ = false;
  pending_share_operation_.clear();
  pending_share_arg_.clear();
  pending_share_save_path_.clear();
  pending_share_body_.clear();
  emit shareOperationFinished(op, ok, error, payload);
  emit stateChanged();
}

void OfficialClient::markTokenInvalid(const QString& message) {
  if (token_invalid_) {
    return;
  }
  token_invalid_ = true;
  has_me_ = false;
  if (!message.isEmpty()) {
    me_error_ = message;
  }
  emit stateChanged();
}

}  // namespace ft::gui
