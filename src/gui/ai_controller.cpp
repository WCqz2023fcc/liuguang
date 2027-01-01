#include "gui/ai_controller.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>

#include "ai/ai_attachments.h"
#include "ai/ai_dsh.h"
#include "ai/ai_markdown.h"
#include "ai/ai_models.h"
#include "ai/ai_official.h"
#include "ai/ai_package.h"
#include "ai/ai_plugins.h"
#include "ai/ai_profile.h"
#include "ai/ai_sessions.h"
#include "ai/ai_tool_summary.h"
#include "gui/ai_official_client.h"
#include "platform/host.h"

namespace ft::gui {
namespace {

constexpr qsizetype kMaxBridgeHeader = 32 * 1024;
constexpr qsizetype kMaxBridgeBody = 256 * 1024;
constexpr qsizetype kMaxStdoutBuffer = 16 * 1024 * 1024;
constexpr qsizetype kMaxStderrBuffer = 128 * 1024;
constexpr qsizetype kMaxModelListBytes = 4 * 1024 * 1024;

QString qtext(const std::string& value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

std::string bytes(const QString& value) { return value.toUtf8().toStdString(); }

QByteArray http_reason(int status) {
  switch (status) {
    case 200:
      return "OK";
    case 400:
      return "Bad Request";
    case 401:
      return "Unauthorized";
    case 404:
      return "Not Found";
    case 405:
      return "Method Not Allowed";
    case 409:
      return "Conflict";
    case 413:
      return "Payload Too Large";
    case 431:
      return "Request Header Fields Too Large";
    case 500:
      return "Internal Server Error";
    default:
      return "Error";
  }
}

QByteArray error_body(const QString& message) {
  QJsonObject object;
  object.insert(QStringLiteral("ok"), false);
  object.insert(QStringLiteral("error"), message);
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QString tail_text(const QString& value, qsizetype limit) {
  if (value.size() <= limit) {
    return value;
  }
  return QStringLiteral("…") + value.right(limit - 1);
}

QString tool_label(const QString& tool) {
  if (tool == QStringLiteral("liuguang_backup")) {
    return QStringLiteral("备份分区");
  }
  if (tool == QStringLiteral("liuguang_flash")) {
    return QStringLiteral("刷入镜像");
  }
  if (tool == QStringLiteral("liuguang_erase")) {
    return QStringLiteral("擦除分区");
  }
  if (tool == QStringLiteral("liuguang_reboot")) {
    return QStringLiteral("重启设备");
  }
  return tool;
}

bool action_is_high_risk(const QString& tool) {
  return tool == QStringLiteral("liuguang_flash") ||
         tool == QStringLiteral("liuguang_erase");
}

QString action_risk_note(const QString& tool) {
  if (tool == QStringLiteral("liuguang_flash")) {
    return QStringLiteral(
        "高风险：刷入会覆盖目标分区，错误镜像可能导致设备无法启动或数据丢失"
        "请确认设备、分区、镜像来源与槽位匹配");
  }
  if (tool == QStringLiteral("liuguang_erase")) {
    return QStringLiteral(
        "高风险：擦除会清空目标分区，通常无法恢复；错误分区可能导致设备无法启动");
  }
  if (tool == QStringLiteral("liuguang_backup")) {
    return QStringLiteral(
        "中风险：从设备读取分区内容会生成本地镜像文件，不会写入设备；"
        "请保持连接稳定并确保存储空间充足");
  }
  return QStringLiteral("中风险：重启会中断当前连接，并可能让未完成的操作失败；EDL 不受支持");
}

bool valid_partition_name(const QString& value) {
  if (value.isEmpty() || value.size() > 128 || value.startsWith(QLatin1Char('-'))) {
    return false;
  }
  return std::none_of(value.begin(), value.end(), [](QChar character) {
    return character.isSpace() || character == QLatin1Char('/') ||
           character == QLatin1Char('\\');
  });
}

QJsonObject to_json_object(const nlohmann::json& value) {
  const QByteArray bytes = QByteArray::fromStdString(value.dump(
      -1, ' ', false, nlohmann::json::error_handler_t::replace));
  const QJsonDocument document = QJsonDocument::fromJson(bytes);
  return document.isObject() ? document.object() : QJsonObject();
}

QString local_path_from_argument(const QString& value) {
  QString cleaned = value.trimmed();
  if (cleaned.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
    const QUrl url(cleaned);
    if (url.isLocalFile()) {
      cleaned = url.toLocalFile();
    }
  }
  return cleaned;
}

QString timestamp_text(qint64 epoch_ms) {
  if (epoch_ms <= 0) {
    return {};
  }
  return QDateTime::fromMSecsSinceEpoch(epoch_ms).toString(QStringLiteral("MM-dd HH:mm"));
}

bool only_argument_keys(const QJsonObject& arguments,
                        std::initializer_list<const char*> allowed) {
  for (auto iterator = arguments.begin(); iterator != arguments.end(); ++iterator) {
    const std::string key = iterator.key().toStdString();
    bool found = false;
    for (const char* candidate : allowed) {
      if (key == candidate) {
        found = true;
        break;
      }
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

}  // namespace

AiController::AiController(QObject* parent) : QObject(parent) {
  QString data_dir = qEnvironmentVariable("LIUGUANG_DATA_DIR").trimmed();
  if (data_dir.isEmpty()) {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) {
      base = QDir::homePath() + QStringLiteral("/.local/share");
    }
    data_dir = base + QStringLiteral("/liuguang");
  }
  paths_ = ft::ai::Paths::for_data_dir(
      platform::path_from_utf8(bytes(QDir::cleanPath(data_dir))));
  paths_.bundled_ai_dir = ft::ai::find_bundled_ai_dir();
  ft::ai::seed_bundled_home(paths_);

  const ft::ai::SettingsLoadResult loaded = ft::ai::load_settings(paths_);
  settings_ = loaded.settings;
  has_api_key_ = loaded.has_api_key;
  if (!loaded.ok) {
    error_message_ = qtext(loaded.error);
  }

  process_ = new QProcess(this);
  network_ = new QNetworkAccessManager(this);
  official_ = new OfficialClient(paths_, QString(), this);
  connect(official_, &OfficialClient::stateChanged, this,
          &AiController::handle_official_state);
  connect(official_, &OfficialClient::registrationFinished, this,
          &AiController::handle_official_registration);
  connect(official_, &OfficialClient::modelsFinished, this,
          &AiController::handle_official_models);
  connect(official_, &OfficialClient::meFinished, this,
          &AiController::handle_official_me);
  connect(official_, &OfficialClient::githubChanged, this,
          &AiController::handle_github_changed);
  process_->setProcessChannelMode(QProcess::SeparateChannels);
  connect(process_, &QProcess::started, this, [this] {
    if (!run_active_ || process_ == nullptr) {
      return;
    }
    if (cancel_requested_) {
      process_->closeWriteChannel();
      process_->kill();
      return;
    }
    process_->write(pending_task_.toUtf8());
    process_->write("\n");
    process_->closeWriteChannel();
  });
  connect(process_, &QProcess::readyReadStandardOutput, this, [this] {
    if (process_ == nullptr) {
      return;
    }
    if (!run_active_) {
      process_->readAllStandardOutput();
      return;
    }
    stdout_buffer_.append(process_->readAllStandardOutput());
    if (stdout_buffer_.size() > kMaxStdoutBuffer) {
      process_->kill();
      return;
    }
    qsizetype newline = -1;
    while ((newline = stdout_buffer_.indexOf('\n')) >= 0) {
      const QByteArray line = stdout_buffer_.left(newline);
      stdout_buffer_.remove(0, newline + 1);
      process_stdout_line(line);
    }
  });
  connect(process_, &QProcess::readyReadStandardError, this, [this] {
    if (process_ == nullptr) {
      return;
    }
    stderr_buffer_.append(process_->readAllStandardError());
    process_stderr_buffer();
  });
  connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart && run_active_) {
      finalize_run(-1, false, QStringLiteral("无法启动 AI 运行时：") + process_->errorString());
    }
  });
  connect(process_, &QProcess::finished, this,
          [this](int exit_code, QProcess::ExitStatus status) {
            if (!run_active_ || process_ == nullptr) {
              return;
            }
            stdout_buffer_.append(process_->readAllStandardOutput());
            stderr_buffer_.append(process_->readAllStandardError());
            process_stderr_buffer();
            qsizetype newline = -1;
            while ((newline = stdout_buffer_.indexOf('\n')) >= 0) {
              const QByteArray line = stdout_buffer_.left(newline);
              stdout_buffer_.remove(0, newline + 1);
              process_stdout_line(line);
            }
            if (!stdout_buffer_.isEmpty()) {
              const QByteArray line = stdout_buffer_;
              stdout_buffer_.clear();
              process_stdout_line(line);
            }
            finalize_run(exit_code, status == QProcess::CrashExit);
          });
  prompt_plugin_active_ = ft::ai::assistant_prompt_active(
      paths_, ft::ai::effective_prompt_plugin_enabled(settings_));
  refresh_models();
  refreshSessions();
  if (settings_.api_source == ft::ai::ApiSource::OfficialQuota && settings_.enabled) {
    refreshOfficial();
  }
}

AiController::~AiController() {
  clear_pending_action(false);
  stop_bridge();
  if (process_ != nullptr && process_->state() != QProcess::NotRunning) {
    process_->kill();
    process_->waitForFinished(1000);
  }
}

void AiController::setDeviceSnapshotProvider(std::function<ft::ai::DeviceSnapshot()> provider) {
  snapshot_provider_ = std::move(provider);
}

void AiController::setLiveDeviceStateProvider(LiveDeviceStateProvider provider) {
  live_device_state_provider_ = std::move(provider);
}

void AiController::setLogSink(std::function<void(const QString&)> sink) {
  log_sink_ = std::move(sink);
}

void AiController::setRecentLogsProvider(std::function<QStringList()> provider) {
  recent_logs_provider_ = std::move(provider);
}

void AiController::setActionExecutor(ActionExecutor executor) {
  action_executor_ = std::move(executor);
}

void AiController::setActionCanceller(std::function<void()> canceller) {
  action_canceller_ = std::move(canceller);
}

void AiController::setOperationBlocker(std::function<bool()> blocker) {
  operation_blocker_ = std::move(blocker);
}

bool AiController::configured() const {
  ft::ai::Settings probe = settings_;
  probe.enabled = true;
  return !ft::ai::validate_settings(probe, has_api_key_).has_value();
}

bool AiController::runtimeReady() const { return paths_.runtime_ready(); }

bool AiController::canSend() const {
  if (!settings_.enabled || !configured() || !runtimeReady() || busy_ ||
      !importing_sources_.isEmpty()) {
    return false;
  }
  if (settings_.api_source == ft::ai::ApiSource::OfficialQuota && officialSendBlocked()) {
    return false;
  }
  return true;
}

QString AiController::baseUrl() const { return qtext(settings_.base_url); }

QString AiController::defaultBaseUrl() const {
  return QString::fromLatin1(ft::ai::kDefaultBaseUrl);
}

QString AiController::apiSource() const {
  const std::string_view token = ft::ai::api_source_token(settings_.api_source);
  return QString::fromLatin1(token.data(), static_cast<qsizetype>(token.size()));
}

QString AiController::accessLevel() const {
  const std::string_view token = ft::ai::access_level_token(settings_.access_level);
  return QString::fromLatin1(token.data(), static_cast<qsizetype>(token.size()));
}

QString AiController::accessLevelLabel() const {
  return qtext(ft::ai::access_level_label(settings_.access_level));
}

QString AiController::officialBaseUrl() const {
  if (official_ != nullptr) {
    return official_->baseUrl();
  }
  return QString::fromStdString(ft::ai::official_base_url());
}

QString AiController::officialDefaultModel() const {
  return QString::fromLatin1(ft::ai::kOfficialDefaultModel);
}

bool AiController::officialRegistered() const {
  return official_ != nullptr && official_->hasToken();
}

bool AiController::officialTokenInvalid() const {
  return official_ != nullptr && official_->tokenInvalid();
}

bool AiController::officialBusy() const {
  return official_ != nullptr && official_->busy();
}

QString AiController::officialDeviceId() const {
  return official_ != nullptr ? official_->deviceId() : QString();
}

QString AiController::officialQuotaSummary() const {
  if (official_ == nullptr || !official_->hasMe()) {
    return {};
  }
  return qtext(ft::ai::quota_summary(official_->me()));
}

QString AiController::officialAccountSummary() const {
  if (official_ == nullptr || !official_->hasMe()) {
    return {};
  }
  return qtext(ft::ai::account_summary(official_->me()));
}

bool AiController::officialAccountBound() const {
  return official_ != nullptr && official_->hasMe() &&
         official_->me().account.bound;
}

bool AiController::officialSendBlocked() const {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota) {
    return false;
  }
  if (official_ == nullptr) {
    return true;
  }
  if (official_->tokenInvalid() || !official_->hasToken() || !official_->hasMe()) {
    return true;
  }
  return !official_->me().account.bound;
}

QString AiController::officialSendBlockReason() const {
  if (!officialSendBlocked() || official_ == nullptr) {
    return {};
  }
  const QString login_prompt = officialLoginPrompt();
  if (official_->tokenInvalid()) {
    const QString error = official_->meError();
    if (!error.isEmpty()) {
      return error;
    }
    return QStringLiteral("官方设备令牌已失效（HTTP 401），请在 AI 助手设置面板的“账号与额度”中重新注册设备；") +
           login_prompt;
  }
  if (!official_->hasToken()) {
    const QString registration_error = official_->registrationError();
    if (!registration_error.isEmpty()) {
      return registration_error;
    }
    return QStringLiteral("正在注册官方设备…完成后请登录 GitHub");
  }
  if (!official_->hasMe()) {
    const QString error = official_->meError();
    if (!error.isEmpty()) {
      return error;
    }
    return QStringLiteral("正在读取官方账号状态…");
  }
  return login_prompt;
}

QString AiController::officialLoginPrompt() const {
  return QString::fromUtf8(ft::ai::kOfficialLoginRequiredMessage);
}

QString AiController::officialRegistrationError() const {
  return official_ != nullptr ? official_->registrationError() : QString();
}

QString AiController::officialMeError() const {
  return official_ != nullptr ? official_->meError() : QString();
}

bool AiController::githubLoginActive() const {
  return official_ != nullptr && official_->githubActive();
}

bool AiController::githubBusy() const {
  return official_ != nullptr && official_->githubBusy();
}

QString AiController::githubUserCode() const {
  return official_ != nullptr ? official_->githubUserCode() : QString();
}

QString AiController::githubVerificationUri() const {
  return official_ != nullptr ? official_->githubVerificationUri() : QString();
}

QString AiController::githubStatus() const {
  return official_ != nullptr ? official_->githubStatus() : QString();
}

QString AiController::githubError() const {
  return official_ != nullptr ? official_->githubError() : QString();
}

QString AiController::model() const { return qtext(settings_.model); }

QVariantList AiController::messages() const {
  QVariantList list;
  for (const ft::ai::ChatMessage& message : conversation_.messages()) {
    QVariantMap item;
    switch (message.role) {
      case ft::ai::ChatRole::User:
        item.insert(QStringLiteral("role"), QStringLiteral("user"));
        break;
      case ft::ai::ChatRole::Assistant:
        item.insert(QStringLiteral("role"), QStringLiteral("assistant"));
        break;
      case ft::ai::ChatRole::Tool:
        item.insert(QStringLiteral("role"), QStringLiteral("tool"));
        break;
    }
    item.insert(QStringLiteral("kind"), qtext(message.kind));
    item.insert(QStringLiteral("text"), qtext(message.text));
    item.insert(QStringLiteral("tool"), qtext(message.tool));
    item.insert(QStringLiteral("callId"), qtext(message.call_id));
    item.insert(QStringLiteral("input"), qtext(message.input));
    item.insert(QStringLiteral("status"), qtext(message.status));
    item.insert(QStringLiteral("result"), qtext(message.result));
    item.insert(QStringLiteral("error"), qtext(message.error));
    if (message.role == ft::ai::ChatRole::Tool) {
      const ft::ai::ToolSummary summary = ft::ai::summarize_tool_call(
          message.tool, message.input, message.result, message.status, message.error);
      item.insert(QStringLiteral("summary"), qtext(summary.summary));
      item.insert(QStringLiteral("failed"), summary.failed);
      item.insert(QStringLiteral("running"), summary.running);
    }
    list.append(item);
  }
  return list;
}

QString AiController::dataDir() const {
  return qtext(platform::path_to_utf8(paths_.data_dir));
}

QString AiController::runtimeMessage() const { return qtext(paths_.runtime_problem()); }

QString AiController::sessionId() const { return qtext(conversation_.session_id()); }

QString AiController::promptPluginStatus() const {
  if (ft::ai::prompt_plugin_forced(settings_)) {
    return QStringLiteral("使用流光限额 API 时提示词插件强制开启");
  }
  if (!settings_.prompt_plugin_enabled) {
    return QStringLiteral("提示词插件已关闭，使用内置提示词");
  }
  if (!ft::ai::assistant_prompt_bundle_installed(paths_)) {
    return QStringLiteral("提示词插件未安装，使用内置提示词");
  }
  if (!ft::ai::assistant_prompt_switch_enabled(paths_)) {
    return QStringLiteral("profile 已关闭提示词插件，使用内置提示词");
  }
  return QStringLiteral("提示词插件已启用");
}

QVariantList AiController::models() const {
  QVariantList list;
  if (!settings_.model.empty()) {
    QVariantMap model;
    model.insert(QStringLiteral("id"), qtext(settings_.model));
    model.insert(QStringLiteral("name"), qtext(settings_.model));
    model.insert(QStringLiteral("provider"), qtext(ft::ai::provider_base_url(settings_)));
    model.insert(QStringLiteral("active"), settings_.enabled);
    list.append(model);
  }
  return list;
}

void AiController::refresh_models() {
  emit modelsChanged();
}

void AiController::cancel_model_fetch() {
  ++model_fetch_generation_;
  if (model_reply_ != nullptr) {
    disconnect(model_reply_, nullptr, this, nullptr);
    model_reply_->abort();
    model_reply_->deleteLater();
    model_reply_ = nullptr;
  }
  fetching_models_ = false;
  model_fetch_url_.clear();
  model_fetch_key_.clear();
}

QString AiController::apply_profile_and_prompt(const ft::ai::Settings& settings) {
  QString warning;
  if (const ft::ai::ProfileResult profile = ft::ai::ensure_profile(paths_);
      !profile.ok) {
    warning = qtext(profile.error);
  } else if (!profile.warning.empty()) {
    append_log(qtext(profile.warning));
  }
  if (warning.isEmpty()) {
    if (const ft::ai::ProfileResult switched = ft::ai::set_assistant_prompt_enabled(
            paths_, ft::ai::effective_prompt_plugin_enabled(settings));
        !switched.ok) {
      warning = qtext(switched.error);
    }
  }
  return warning;
}

void AiController::saveSettings(const QString& base_url, const QString& api_key,
                                const QString& model, bool enabled) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再保存 AI 设置"));
    return;
  }
  const QString url = base_url.trimmed();
  const QString model_name = model.trimmed();
  const QString key = api_key.trimmed();
  const bool official = settings_.api_source == ft::ai::ApiSource::OfficialQuota;

  ft::ai::Settings updated = settings_;
  updated.enabled = enabled;
  updated.model = bytes(model_name);
  if (!official) {
    updated.base_url = bytes(url);
  }

  std::optional<std::string> new_key;
  if (!official && !key.isEmpty()) {
    new_key = bytes(key);
  }
  const bool provider_changed = !official && updated.base_url != settings_.base_url;
  const ft::ai::SettingsSaveResult saved = ft::ai::save_settings(paths_, updated, new_key);
  if (!saved.ok) {
    set_error(qtext(saved.error));
    return;
  }
  settings_ = updated;
  has_api_key_ = saved.has_api_key;
  if (provider_changed || new_key.has_value()) {
    cancel_model_fetch();
    fetched_models_.clear();
    model_fetch_message_.clear();
    model_fetch_failed_ = false;
    emit modelFetchChanged();
  }
  const QString warning = apply_profile_and_prompt(updated);
  if (warning.isEmpty()) {
    set_error({});
  } else {
    set_error(QStringLiteral("设置已保存，但提示词插件配置写入失败：") + warning);
  }
  append_log(QStringLiteral("AI 设置已保存（启用=%1，API 来源=%2）")
                 .arg(enabled ? QStringLiteral("是") : QStringLiteral("否"),
                      apiSource()));
  refresh_prompt_state();
  reload_plugin_list();
  refresh_models();
  emit settingsChanged();
  emit stateChanged();
  if (official && official_ != nullptr && warning.isEmpty()) {
    if (official_->tokenInvalid()) {
      set_error(QStringLiteral("设置已保存；官方设备令牌已失效，请重新注册设备"));
    } else if (!official_->hasToken()) {
      refreshOfficial();
    }
  }
}

void AiController::setPromptPluginEnabled(bool enabled) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再切换提示词插件"));
    return;
  }
  if (settings_.prompt_plugin_enabled == enabled &&
      ft::ai::assistant_prompt_active(
          paths_, ft::ai::effective_prompt_plugin_enabled(settings_)) == enabled) {
    return;
  }
  if (ft::ai::prompt_plugin_forced(settings_)) {
    if (!enabled) {
      set_error(QStringLiteral("使用流光限额 API 时，AI 提示词插件必须保持开启"));
    }
    return;
  }
  ft::ai::Settings updated = settings_;
  updated.prompt_plugin_enabled = enabled;
  const ft::ai::SettingsSaveResult saved =
      ft::ai::set_prompt_plugin_enabled(paths_, enabled);
  if (!saved.ok) {
    set_error(qtext(saved.error));
    return;
  }
  settings_ = updated;
  const QString warning = apply_profile_and_prompt(updated);
  if (warning.isEmpty()) {
    set_error({});
  } else {
    set_error(QStringLiteral("提示词插件开关未写入 profile：") + warning);
  }
  append_log(QStringLiteral("AI 提示词插件开关：%1")
                 .arg(enabled ? QStringLiteral("开") : QStringLiteral("关")));
  refresh_prompt_state();
  reload_plugin_list();
  emit settingsChanged();
  emit stateChanged();
}

void AiController::setApiSource(const QString& source) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再切换 API 来源"));
    return;
  }
  const std::optional<ft::ai::ApiSource> parsed =
      ft::ai::api_source_from_token(bytes(source));
  if (!parsed.has_value()) {
    set_error(QStringLiteral("不支持的 AI API 来源"));
    return;
  }
  if (*parsed == settings_.api_source) {
    return;
  }
  const ft::ai::SettingsSaveResult saved = ft::ai::set_api_source(paths_, *parsed);
  if (!saved.ok) {
    set_error(qtext(saved.error));
    return;
  }
  const ft::ai::SettingsLoadResult loaded = ft::ai::load_settings(paths_);
  if (!loaded.ok) {
    set_error(qtext(loaded.error));
    return;
  }
  settings_ = loaded.settings;
  has_api_key_ = loaded.has_api_key;
  cancel_model_fetch();
  fetched_models_.clear();
  model_fetch_message_.clear();
  model_fetch_failed_ = false;
  emit modelFetchChanged();

  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota &&
      official_ != nullptr &&
      (official_->githubActive() || official_->githubBusy())) {
    official_->cancelGithubLogin();
  }
  const QString warning = apply_profile_and_prompt(settings_);
  if (warning.isEmpty()) {
    set_error({});
  } else {
    set_error(QStringLiteral("API 来源已切换，但提示词插件配置写入失败：") + warning);
  }
  append_log(QStringLiteral("AI API 来源已切换为 %1").arg(apiSource()));
  refresh_prompt_state();
  reload_plugin_list();
  refresh_models();
  emit settingsChanged();
  emit stateChanged();
  emit officialChanged();
  if (settings_.api_source == ft::ai::ApiSource::OfficialQuota) {
    refreshOfficial();
  }
}

void AiController::setAccessLevel(const QString& level) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再切换文件访问权限"));
    return;
  }
  if (!importing_sources_.isEmpty()) {
    set_error(QStringLiteral("正在导入附件，请等待完成后再切换文件访问权限"));
    return;
  }
  const std::optional<ft::ai::AccessLevel> parsed =
      ft::ai::access_level_from_token(bytes(level));
  if (!parsed.has_value()) {
    set_error(QStringLiteral("不支持的文件访问权限等级"));
    return;
  }
  if (*parsed == settings_.access_level) {
    return;
  }
  const ft::ai::SettingsSaveResult saved = ft::ai::set_access_level(paths_, *parsed);
  if (!saved.ok) {
    set_error(qtext(saved.error));
    return;
  }
  settings_.access_level = *parsed;
  // A permission-level change starts a fresh conversation: pending actions,
  // session approvals, attachments and the old runtime session must not leak
  // into the new level. The next message launches a new runtime process.
  clear_pending_action(false);
  conversation_.clear();
  approved_paths_.clear();
  attachments_.clear();
  reset_task_steps();
  const QString warning = apply_profile_and_prompt(settings_);
  append_log(QStringLiteral("AI 文件访问权限已切换为：%1，AI 会话已重载")
                 .arg(accessLevelLabel()));
  if (warning.isEmpty()) {
    set_error({});
  } else {
    set_error(QStringLiteral("文件访问权限已切换，但 AI 配置写入失败：") + warning);
  }
  refresh_prompt_state();
  emit attachmentsChanged();
  emit messagesChanged();
  emit sessionChanged();
  emit settingsChanged();
  emit stateChanged();
  refreshSessions();
}

void AiController::refreshOfficial() {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota || official_ == nullptr) {
    return;
  }
  fetched_models_.clear();
  model_fetch_failed_ = false;
  model_fetch_message_ =
      official_->tokenInvalid()
          ? QStringLiteral("官方设备令牌已失效，请重新注册设备")
          : QStringLiteral("正在获取官方模型列表…");
  emit modelFetchChanged();
  official_->refreshAll();
}

void AiController::reregisterOfficialDevice() {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota || official_ == nullptr) {
    return;
  }
  fetched_models_.clear();
  model_fetch_failed_ = false;
  model_fetch_message_ = QStringLiteral("正在重新注册官方设备…");
  emit modelFetchChanged();
  official_->reregister();
}

void AiController::startGithubLogin() {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota || official_ == nullptr) {
    return;
  }
  official_->startGithubLogin();
}

void AiController::cancelGithubLogin() {
  if (official_ != nullptr) {
    official_->cancelGithubLogin();
  }
}

void AiController::unbindGithub() {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota || official_ == nullptr) {
    return;
  }
  official_->unbindGithub();
}

void AiController::refresh_prompt_state() {
  const bool active =
      ft::ai::assistant_prompt_active(paths_,
                                      ft::ai::effective_prompt_plugin_enabled(settings_));
  prompt_plugin_active_ = active;
  emit promptStateChanged();
}

void AiController::handle_official_state() {
  emit officialChanged();
  emit stateChanged();
}

void AiController::handle_official_registration(bool ok, const QString& error) {
  if (ok) {
    append_log(QStringLiteral("官方设备已注册：%1").arg(officialDeviceId()));
  } else {
    if (error.isEmpty()) {
      append_log(QStringLiteral("官方设备注册失败"));
    } else {
      append_log(QStringLiteral("官方设备注册失败：") + error);
    }
    set_error(error.isEmpty() ? QStringLiteral("官方设备注册失败") : error);
  }
  emit officialChanged();
  if (!ok) {
    emit stateChanged();
    return;
  }
  emit stateChanged();
}

void AiController::handle_official_models(bool ok, const QString& error) {
  if (settings_.api_source != ft::ai::ApiSource::OfficialQuota || official_ == nullptr) {
    return;
  }
  if (ok) {
    fetched_models_ = official_->models();
    model_fetch_failed_ = false;
    model_fetch_message_ =
        QStringLiteral("已获取 %1 个官方模型").arg(fetched_models_.size());
  } else {
    model_fetch_failed_ = true;
    model_fetch_message_ =
        error.isEmpty() ? QStringLiteral("获取官方模型列表失败") : error;
  }
  emit modelFetchChanged();
  emit officialChanged();
}

void AiController::handle_official_me(bool ok, const QString& error) {
  if (!ok && !error.isEmpty()) {
    append_log(QStringLiteral("官方额度刷新失败：") + error);
  }
  emit officialChanged();
  emit stateChanged();
}

void AiController::handle_github_changed() {
  emit officialChanged();
  emit githubChanged();
  emit stateChanged();
}

void AiController::sendMessage(const QString& text_value) {
  if (busy_) {
    return;
  }
  if (!importing_sources_.isEmpty()) {
    set_error(QStringLiteral("正在导入附件到 AI 工作区，请等待完成后再发送"));
    return;
  }
  if (operation_blocker_ && operation_blocker_()) {
    set_error(QStringLiteral("刷机配方回放进行中，请等待完成或取消后再发送"));
    return;
  }
  const QString user_text = text_value.trimmed();
  if (user_text.isEmpty()) {
    return;
  }
  if (!settings_.enabled) {
    set_error(QStringLiteral("AI 助手已关闭，请先在 AI 助手设置面板中启用"));
    return;
  }
  if (!configured()) {
    ft::ai::Settings probe = settings_;
    probe.enabled = true;
    const auto problem = ft::ai::validate_settings(probe, has_api_key_);
    set_error(problem.has_value()
                  ? qtext(*problem)
                  : (settings_.api_source == ft::ai::ApiSource::OfficialQuota
                         ? QStringLiteral("请先在 AI 助手设置面板中完成官方模型配置")
                         : QStringLiteral("请先在 AI 助手设置面板中填写 API Key 和模型")));
    return;
  }
  if (!runtimeReady()) {
    set_error(qtext(paths_.runtime_problem()));
    return;
  }
  if (settings_.api_source == ft::ai::ApiSource::OfficialQuota && official_ != nullptr) {
    if (officialSendBlocked()) {
      const QString reason = officialSendBlockReason();
      if (!official_->hasToken()) {
        official_->ensureRegistered();
      } else if (!official_->hasMe() && !official_->tokenInvalid()) {
        official_->fetchMe();
      }
      set_error(reason.isEmpty() ? officialLoginPrompt() : reason);
      return;
    }
  }

  const ft::ai::ProfileResult profile = ft::ai::ensure_profile(paths_);
  if (!profile.ok) {
    set_error(qtext(profile.error));
    return;
  }
  if (!profile.warning.empty()) {
    append_log(qtext(profile.warning));
  }
  refresh_prompt_state();
  const ft::ai::ProfileResult overlay =
      ft::ai::write_model_overlay(paths_, settings_, prompt_plugin_active_);
  if (!overlay.ok) {
    set_error(qtext(overlay.error));
    return;
  }
  if (!start_bridge()) {
    return;
  }
  const std::string api_key = ft::ai::read_provider_api_key(paths_, settings_);
  if (api_key.empty()) {
    set_error(settings_.api_source == ft::ai::ApiSource::OfficialQuota
                  ? QStringLiteral("官方设备尚未注册完成，请稍后重试")
                  : QStringLiteral("API Key 尚未保存"));
    return;
  }

  ft::ai::DeviceSnapshot snapshot;
  if (snapshot_provider_) {
    try {
      snapshot = snapshot_provider_();
    } catch (const std::exception& error) {
      set_error(QStringLiteral("读取当前设备信息失败：") + QString::fromUtf8(error.what()));
      return;
    } catch (...) {
      set_error(QStringLiteral("读取当前设备信息失败"));
      return;
    }
  }
  snapshot.captured_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();

  std::vector<ft::ai::Attachment> attachments;
  attachments.reserve(static_cast<std::size_t>(attachments_.size()));
  for (const QVariant& entry : attachments_) {
    const QVariantMap map = entry.toMap();
    ft::ai::Attachment attachment;
    attachment.name = bytes(map.value(QStringLiteral("name")).toString());
    attachment.path = bytes(map.value(QStringLiteral("path")).toString());
    attachment.size =
        static_cast<std::uintmax_t>(map.value(QStringLiteral("size")).toULongLong());
    attachment.directory = map.value(QStringLiteral("directory")).toBool();
    attachments.push_back(std::move(attachment));
  }

  conversation_.begin_run();
  conversation_.add_user(bytes(user_text));
  pending_task_ =
      qtext(ft::ai::compose_task_prompt(snapshot, bytes(user_text), attachments));
  current_api_key_ = qtext(api_key);
  clear_process_buffers();
  run_active_ = true;
  cancel_requested_ = false;
  busy_ = true;
  reset_task_steps();
  append_task_step(QStringLiteral("读取当前设备"), QStringLiteral("已注入当前设备上下文"),
                   QStringLiteral("completed"));
  task_model_step_ = static_cast<int>(task_steps_.size());
  append_task_step(QStringLiteral("模型处理"), QStringLiteral("正在推理并调用工具"),
                   QStringLiteral("running"));
  attachments_.clear();
  set_error({});
  emit attachmentsChanged();
  emit messagesChanged();
  emit busyChanged();
  emit stateChanged();

  start_process(pending_task_, api_key);
}

void AiController::newConversation() {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再新建对话"));
    return;
  }
  if (!importing_sources_.isEmpty()) {
    set_error(QStringLiteral("正在导入附件，请等待完成后再新建对话"));
    return;
  }
  conversation_.clear();
  clear_pending_action(false);
  approved_paths_.clear();
  attachments_.clear();
  reset_task_steps();
  set_error({});
  emit attachmentsChanged();
  emit messagesChanged();
  emit sessionChanged();
  emit stateChanged();
  refreshSessions();
}

void AiController::refreshSessions() {
  QVariantList list;
  const QString current = sessionId();
  for (const ft::ai::SessionSummary& summary : ft::ai::list_sessions(paths_)) {
    QVariantMap item;
    item.insert(QStringLiteral("id"), qtext(summary.id));
    item.insert(QStringLiteral("title"),
                summary.title.empty() ? QStringLiteral("未命名会话") : qtext(summary.title));
    item.insert(QStringLiteral("updatedAt"), timestamp_text(summary.updated_at_ms));
    item.insert(QStringLiteral("messageCount"),
                static_cast<int>(summary.message_count));
    item.insert(QStringLiteral("current"), qtext(summary.id) == current);
    list.append(item);
  }
  sessions_ = std::move(list);
  emit sessionsChanged();
}

void AiController::openSession(const QString& session_id) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成或取消后再切换会话"));
    return;
  }
  if (!importing_sources_.isEmpty()) {
    set_error(QStringLiteral("正在导入附件，请等待完成后再切换会话"));
    return;
  }
  const ft::ai::SessionLoadResult loaded =
      ft::ai::load_session(paths_, bytes(session_id));
  if (!loaded.ok) {
    set_error(qtext(loaded.error));
    return;
  }
  clear_pending_action(false);
  approved_paths_.clear();
  attachments_.clear();
  reset_task_steps();
  conversation_.load_history(loaded.messages, loaded.id);
  set_error({});
  emit attachmentsChanged();
  emit messagesChanged();
  emit sessionChanged();
  emit stateChanged();
  refreshSessions();
}

bool AiController::attachFile(const QString& value) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成后再添加附件"));
    return false;
  }
  const QString local = local_path_from_argument(value);
  if (local.isEmpty()) {
    set_error(QStringLiteral("附件路径为空"));
    return false;
  }
  const QFileInfo info(local);
  if (!info.exists()) {
    set_error(QStringLiteral("附件不存在：") + local);
    return false;
  }
  if (!info.isFile() && !info.isDir()) {
    set_error(QStringLiteral("仅支持拖入文件或目录"));
    return false;
  }
  const QString canonical = info.canonicalFilePath();
  if (canonical.isEmpty()) {
    set_error(QStringLiteral("无法解析附件路径：") + local);
    return false;
  }
  const QString name =
      info.fileName().isEmpty() ? info.absoluteFilePath() : info.fileName();
  if (is_inside_workspace(canonical)) {
    add_attachment_item(canonical, name, static_cast<qlonglong>(info.size()),
                        info.isDir());
    emit attachmentsChanged();
    return true;
  }
  if (imported_paths_.contains(canonical)) {
    const QString copied = imported_paths_.value(canonical);
    bool still_attached = false;
    for (const QVariant& value : attachments_) {
      const QVariantMap item = value.toMap();
      if (item.value(QStringLiteral("sourcePath")).toString() == canonical &&
          item.value(QStringLiteral("path")).toString() == copied &&
          QFileInfo::exists(copied)) {
        still_attached = true;
        break;
      }
    }
    if (still_attached) {
      return true;
    }
    imported_paths_.remove(canonical);
  }
  if (importing_sources_.contains(canonical)) {
    return true;
  }
  if (info.isDir() &&
      ft::ai::path_is_within(paths_.workspace_dir(),
                             platform::path_from_utf8(bytes(canonical)))) {
    set_error(QStringLiteral("不能导入包含 AI 工作区的目录，请选择更具体的文件或目录"));
    return false;
  }

  const QString uploads = qtext(platform::path_to_utf8(paths_.uploads_dir()));
  const QString import_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  const QString target = QDir(uploads).filePath(import_id + QStringLiteral("/") + name);
  const bool directory = info.isDir();
  importing_sources_.insert(canonical);
  emit attachmentsChanged();
  emit stateChanged();

  auto* watcher = new QFutureWatcher<QString>(this);
  connect(watcher, &QFutureWatcher<QString>::finished, this,
          [this, watcher, canonical, target, name, directory] {
            QString failure;
            try {
              failure = watcher->result();
            } catch (const std::exception& error) {
              failure = QStringLiteral("复制附件失败：") + QString::fromUtf8(error.what());
            } catch (...) {
              failure = QStringLiteral("复制附件失败");
            }
            watcher->deleteLater();
            importing_sources_.remove(canonical);
            if (!failure.isEmpty()) {
              set_error(QStringLiteral("导入附件失败：") + failure);
            } else {
              const QFileInfo copied_info(target);
              const QString copied_canonical =
                  copied_info.canonicalFilePath().isEmpty()
                      ? target
                      : copied_info.canonicalFilePath();
              imported_paths_.insert(canonical, copied_canonical);
              add_attachment_item(copied_canonical, name,
                                  static_cast<qlonglong>(copied_info.size()),
                                  directory, canonical);
              append_log(QStringLiteral("AI 附件已导入工作区：%1").arg(name));
            }
            emit attachmentsChanged();
            emit stateChanged();
          });
  watcher->setFuture(QtConcurrent::run(
      [source = canonical, target] {
        const ft::ai::AttachmentCopyResult result = ft::ai::copy_attachment(
            platform::path_from_utf8(bytes(source)),
            platform::path_from_utf8(bytes(target)));
        return result.ok ? QString() : qtext(result.error);
      }));
  return true;
}

bool AiController::attachFileReference(const QString& value) {
  if (busy_) {
    set_error(QStringLiteral("正在回答，请等待完成后再添加附件"));
    return false;
  }
  const QString local = local_path_from_argument(value);
  if (local.isEmpty()) {
    set_error(QStringLiteral("附件路径为空"));
    return false;
  }
  const QFileInfo info(local);
  if (!info.exists()) {
    set_error(QStringLiteral("附件不存在：") + local);
    return false;
  }
  if (!info.isFile() && !info.isDir()) {
    set_error(QStringLiteral("仅支持选择文件或目录"));
    return false;
  }
  const QString canonical = info.canonicalFilePath();
  if (canonical.isEmpty()) {
    set_error(QStringLiteral("无法解析附件路径：") + local);
    return false;
  }
  const QString name =
      info.fileName().isEmpty() ? info.absoluteFilePath() : info.fileName();
  add_attachment_item(canonical, name, static_cast<qlonglong>(info.size()),
                      info.isDir());
  append_log(QStringLiteral("AI 已选择本地文件：%1").arg(name));
  emit attachmentsChanged();
  return true;
}

void AiController::removeAttachment(const QString& path) {
  if (busy_) {
    return;
  }
  const QString local = local_path_from_argument(path);
  const QFileInfo info(local);
  const QString canonical = info.exists() ? info.canonicalFilePath() : local;
  approved_paths_.remove(canonical);
  bool removed = false;
  for (int index = static_cast<int>(attachments_.size()) - 1; index >= 0; --index) {
    const QVariantMap item = attachments_.at(index).toMap();
    const QString item_path = item.value(QStringLiteral("path")).toString();
    const QString source_path = item.value(QStringLiteral("sourcePath")).toString();
    if (item_path == canonical || source_path == canonical) {
      approved_paths_.remove(item_path);
      if (!source_path.isEmpty()) {
        approved_paths_.remove(source_path);
      }
      attachments_.removeAt(index);
      removed = true;
    }
  }
  if (removed) {
    emit attachmentsChanged();
  }
}

bool AiController::is_inside_workspace(const QString& canonical) const {
  return ft::ai::path_is_within(
      platform::path_from_utf8(bytes(canonical)), paths_.workspace_dir());
}

void AiController::add_attachment_item(const QString& path, const QString& name,
                                       qlonglong size, bool directory,
                                       const QString& source_path) {
  approved_paths_.insert(path);
  if (!source_path.isEmpty()) {
    approved_paths_.insert(source_path);
  }
  for (const QVariant& value : attachments_) {
    if (value.toMap().value(QStringLiteral("path")).toString() == path) {
      return;
    }
  }
  QVariantMap item;
  item.insert(QStringLiteral("name"), name);
  item.insert(QStringLiteral("path"), path);
  item.insert(QStringLiteral("size"), size);
  item.insert(QStringLiteral("directory"), directory);
  if (!source_path.isEmpty()) {
    item.insert(QStringLiteral("sourcePath"), source_path);
  }
  attachments_.append(item);
}

std::optional<QString> AiController::resolve_allowed_path(const QString& value,
                                                          bool allow_directory) const {
  const QString local = local_path_from_argument(value);
  if (local.isEmpty()) {
    return std::nullopt;
  }
  const QFileInfo info(local);
  if (!info.exists() || (!info.isFile() && !info.isDir())) {
    return std::nullopt;
  }
  if (!allow_directory && !info.isFile()) {
    return std::nullopt;
  }
  const QString canonical = info.canonicalFilePath();
  if (canonical.isEmpty()) {
    return std::nullopt;
  }
  if (approved_paths_.contains(canonical)) {
    return canonical;
  }
  if (is_inside_workspace(canonical)) {
    return canonical;
  }
  if (settings_.access_level != ft::ai::AccessLevel::Standard) {
    return canonical;
  }
  return std::nullopt;
}

bool AiController::handle_read_tool(QTcpSocket* socket, const QString& tool,
                                    const QJsonObject& arguments) {
  if (tool == QStringLiteral("liuguang_device_state")) {
    if (!arguments.isEmpty()) {
      respond_tool_error(socket, QStringLiteral("该工具不接受参数"));
      return true;
    }
    if (live_device_state_provider_) {
      const QPointer<AiController> self(this);
      const QPointer<QTcpSocket> safe_socket(socket);
      try {
        live_device_state_provider_(
            [self, safe_socket](bool ok, ft::ai::DeviceSnapshot snapshot,
                                const QString& error) {
              if (self.isNull() || safe_socket.isNull()) {
                return;
              }
              if (!ok) {
                self->respond_tool_error(
                    safe_socket,
                    error.isEmpty() ? QStringLiteral("读取设备状态失败") : error);
                return;
              }
              if (snapshot.captured_at.empty()) {
                snapshot.captured_at =
                    QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
              }
              self->respond_tool_success(
                  safe_socket,
                  QJsonObject::fromVariantMap(self->device_snapshot_map(snapshot)));
            });
      } catch (const std::exception& error) {
        respond_tool_error(socket, QStringLiteral("读取设备状态失败：") +
                                       QString::fromUtf8(error.what()));
      } catch (...) {
        respond_tool_error(socket, QStringLiteral("读取设备状态失败"));
      }
      return true;
    }
    ft::ai::DeviceSnapshot snapshot;
    try {
      if (snapshot_provider_) {
        snapshot = snapshot_provider_();
      }
    } catch (const std::exception& error) {
      respond_tool_error(socket, QStringLiteral("读取设备状态失败：") +
                                     QString::fromUtf8(error.what()));
      return true;
    } catch (...) {
      respond_tool_error(socket, QStringLiteral("读取设备状态失败"));
      return true;
    }
    snapshot.captured_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
    respond_tool_success(socket, QJsonObject::fromVariantMap(device_snapshot_map(snapshot)));
    return true;
  }
  if (tool == QStringLiteral("liuguang_parse_package")) {
    if (!only_argument_keys(arguments, {"path"})) {
      respond_tool_error(socket, QStringLiteral("包含未知参数"));
      return true;
    }
    const QJsonValue path_value = arguments.value(QStringLiteral("path"));
    if (!path_value.isString()) {
      respond_tool_error(socket, QStringLiteral("必须提供字符串参数 path"));
      return true;
    }
    const std::optional<QString> path =
        resolve_allowed_path(path_value.toString(), true);
    if (!path.has_value()) {
      respond_tool_error(
          socket,
          QStringLiteral("路径不在流光 AI 工作区，也不是用户在本会话中选择或拖入的附件；"
                         "可在 AI 助手设置面板的“权限等级”中切换文件访问权限"));
      return true;
    }
    ft::ai::PackageParseResult parsed = ft::ai::parse_flash_package(
        platform::path_from_utf8(bytes(*path)));
    if (!parsed.ok) {
      QJsonObject failure;
      failure.insert(QStringLiteral("path"), *path);
      failure.insert(QStringLiteral("success"), false);
      failure.insert(QStringLiteral("error"), qtext(parsed.error));
      recent_packages_.append(failure);
      while (recent_packages_.size() > 5) {
        recent_packages_.removeFirst();
      }
      respond_tool_error(socket, qtext(parsed.error));
      return true;
    }
    QJsonObject package = to_json_object(parsed.data);
    package.insert(QStringLiteral("success"), true);
    recent_packages_.append(package);
    while (recent_packages_.size() > 5) {
      recent_packages_.removeFirst();
    }
    respond_tool_success(socket, package);
    return true;
  }
  if (tool == QStringLiteral("liuguang_recent_logs")) {
    if (!only_argument_keys(arguments, {"limit"})) {
      respond_tool_error(socket, QStringLiteral("包含未知参数"));
      return true;
    }
    int limit = 100;
    if (arguments.contains(QStringLiteral("limit"))) {
      const QJsonValue limit_value = arguments.value(QStringLiteral("limit"));
      if (!limit_value.isDouble()) {
        respond_tool_error(socket, QStringLiteral("limit 必须是整数"));
        return true;
      }
      const double raw = limit_value.toDouble();
      if (raw < 1 || raw > 500) {
        respond_tool_error(socket, QStringLiteral("limit 必须在 1 到 500 之间"));
        return true;
      }
      limit = static_cast<int>(raw);
    }
    const QStringList lines = recent_logs_provider_ ? recent_logs_provider_() : QStringList();
    constexpr qsizetype kMaxLogResultChars = 64 * 1024;
    constexpr qsizetype kMaxLogLineChars = 4096;
    QStringList selected;
    qsizetype total_chars = 0;
    bool truncated = lines.size() > limit;
    for (int index = static_cast<int>(lines.size()) - 1;
         index >= 0 && selected.size() < limit; --index) {
      QString line = lines.at(index);
      if (line.size() > kMaxLogLineChars) {
        line = tail_text(line, kMaxLogLineChars);
        truncated = true;
      }
      if (total_chars + line.size() > kMaxLogResultChars) {
        truncated = true;
        break;
      }
      selected.append(line);
      total_chars += line.size();
    }
    std::reverse(selected.begin(), selected.end());
    QJsonArray output;
    for (const QString& line : selected) {
      output.append(line);
    }
    QJsonObject result;
    result.insert(QStringLiteral("source"), QStringLiteral("liuguang-run-log"));
    result.insert(QStringLiteral("available"), lines.size());
    result.insert(QStringLiteral("returned"), output.size());
    result.insert(QStringLiteral("truncated"), truncated);
    result.insert(QStringLiteral("lines"), output);
    respond_tool_success(socket, result);
    return true;
  }
  return false;
}

bool AiController::begin_action(QTcpSocket* socket, const QString& tool,
                                const QJsonObject& arguments) {
  if (pending_action_.has_value()) {
    respond_tool_error(socket, QStringLiteral("已有写操作正在等待用户确认"));
    return true;
  }

  QJsonObject normalized = arguments;
  QString partition;
  QString image;
  QString source;
  QString target;
  if (tool == QStringLiteral("liuguang_backup") ||
      tool == QStringLiteral("liuguang_erase") ||
      tool == QStringLiteral("liuguang_flash")) {
    if (!only_argument_keys(arguments, tool == QStringLiteral("liuguang_flash")
                                           ? std::initializer_list<const char*>{"partition", "image"}
                                           : std::initializer_list<const char*>{"partition"})) {
      respond_tool_error(socket, QStringLiteral("包含未知参数"));
      return true;
    }
    partition = arguments.value(QStringLiteral("partition")).toString().trimmed();
    if (!valid_partition_name(partition)) {
      respond_tool_error(socket, QStringLiteral("分区名无效"));
      return true;
    }
    normalized.insert(QStringLiteral("partition"), partition);
    if (tool == QStringLiteral("liuguang_flash")) {
      const QJsonValue image_value = arguments.value(QStringLiteral("image"));
      if (!image_value.isString()) {
        respond_tool_error(socket, QStringLiteral("刷入操作必须提供字符串参数 image"));
        return true;
      }
      const std::optional<QString> resolved =
          resolve_allowed_path(image_value.toString(), false);
      if (!resolved.has_value()) {
        respond_tool_error(
            socket,
            QStringLiteral("镜像路径不在流光 AI 工作区，也不是用户在本会话中选择或拖入的"
                           "附件；可在 AI 助手设置面板的“权限等级”中切换文件访问权限"));
        return true;
      }
      image = *resolved;
      normalized.insert(QStringLiteral("image"), image);
      source = image;
    } else if (tool == QStringLiteral("liuguang_backup")) {
      source = QStringLiteral("设备分区内容（只读提取）");
    } else {
      source = QStringLiteral("设备当前分区数据");
    }
  } else if (tool == QStringLiteral("liuguang_reboot")) {
    if (!only_argument_keys(arguments, {"target"})) {
      respond_tool_error(socket, QStringLiteral("包含未知参数"));
      return true;
    }
    target = arguments.value(QStringLiteral("target")).toString().trimmed();
    if (target != QStringLiteral("system") && target != QStringLiteral("recovery") &&
        target != QStringLiteral("bootloader") && target != QStringLiteral("fastbootd")) {
      respond_tool_error(socket,
                         QStringLiteral("重启目标必须是 system、recovery、bootloader 或 fastbootd"));
      return true;
    }
    normalized.insert(QStringLiteral("target"), target);
    source = QStringLiteral("当前设备");
  } else {
    return false;
  }

  ft::ai::DeviceSnapshot snapshot;
  try {
    if (snapshot_provider_) {
      snapshot = snapshot_provider_();
    }
  } catch (const std::exception& error) {
    respond_tool_error(socket, QStringLiteral("读取设备状态失败：") +
                                   QString::fromUtf8(error.what()));
    return true;
  } catch (...) {
    respond_tool_error(socket, QStringLiteral("读取设备状态失败"));
    return true;
  }
  if (!snapshot.connected || snapshot.serial.empty()) {
    respond_tool_error(socket, QStringLiteral("没有选中的设备，无法执行写操作"));
    return true;
  }

  QJsonObject context = QJsonObject::fromVariantMap(device_snapshot_map(snapshot));
  context.insert(QStringLiteral("workspace"),
                 qtext(platform::path_to_utf8(paths_.workspace_dir())));
  context.insert(QStringLiteral("backups_dir"),
                 qtext(platform::path_to_utf8(paths_.backups_dir())));

  QJsonArray fields;
  const auto add_field = [&fields](const QString& label, const QString& value) {
    fields.append(QJsonObject{{QStringLiteral("label"), label},
                              {QStringLiteral("value"), value.isEmpty() ? QStringLiteral("—")
                                                                         : value}});
  };
  const QString model = qtext(snapshot.model);
  const QString codename = qtext(snapshot.codename);
  add_field(QStringLiteral("设备"), qtext(snapshot.serial));
  add_field(QStringLiteral("机型"), codename.isEmpty()
                                         ? model
                                         : model + QStringLiteral(" · ") + codename);
  add_field(QStringLiteral("分区"), partition);
  add_field(QStringLiteral("来源"), source);
  add_field(QStringLiteral("风险等级"),
            action_is_high_risk(tool) ? QStringLiteral("高") : QStringLiteral("中"));
  if (tool == QStringLiteral("liuguang_reboot")) {
    add_field(QStringLiteral("重启目标"), target);
  }
  if (tool == QStringLiteral("liuguang_backup")) {
    add_field(QStringLiteral("目标"), QStringLiteral("流光 AI 工作区（自动命名）"));
  }

  const QString id = QString::fromLatin1(
      QByteArray::number(QRandomGenerator::system()->generate64(), 16));
  QJsonObject request;
  request.insert(QStringLiteral("id"), id);
  request.insert(QStringLiteral("tool"), tool);
  request.insert(QStringLiteral("title"),
                 QStringLiteral("确认 AI 操作：") + tool_label(tool));
  request.insert(QStringLiteral("fields"), fields);
  request.insert(QStringLiteral("riskLevel"),
                 action_is_high_risk(tool) ? QStringLiteral("高") : QStringLiteral("中"));
  request.insert(QStringLiteral("risk"), action_risk_note(tool));
  request.insert(QStringLiteral("note"),
                 QStringLiteral("该操作只会在你确认后执行，AI 无法绕过此确认"));

  PendingAction pending;
  pending.id = id;
  pending.tool = tool;
  pending.arguments = normalized;
  pending.context = context;
  pending.socket = socket;
  pending_action_ = std::move(pending);

  task_confirmation_step_ = static_cast<int>(task_steps_.size());
  append_task_step(QStringLiteral("等待用户确认"),
                   tool_label(tool) +
                       (action_is_high_risk(tool) ? QStringLiteral(" · 高风险")
                                                  : QString()),
                   QStringLiteral("running"));
  append_log(QStringLiteral("AI 写操作等待确认：%1").arg(tool_label(tool)));
  emit actionConfirmationRequested(request.toVariantMap());
  return true;
}

void AiController::clear_pending_action(bool dismiss_ui) {
  if (!pending_action_.has_value()) {
    return;
  }
  pending_action_.reset();
  if (dismiss_ui) {
    emit actionConfirmationDismissed();
  }
}

void AiController::finish_pending_action(bool ok, const QJsonObject& result,
                                         const QString& error) {
  if (!pending_action_.has_value()) {
    return;
  }
  const PendingAction action = *pending_action_;
  clear_pending_action(true);
  if (action.socket.isNull()) {
    return;
  }
  if (ok) {
    respond_tool_success(action.socket, result);
  } else {
    respond_tool_error(action.socket, error);
  }
}

bool AiController::confirmAction(const QString& request_id) {
  if (!pending_action_.has_value() || pending_action_->id != request_id) {
    set_error(QStringLiteral("确认请求已失效"));
    return false;
  }
  ft::ai::DeviceSnapshot current;
  try {
    if (snapshot_provider_) {
      current = snapshot_provider_();
    }
  } catch (...) {
    finish_pending_action(false, {}, QStringLiteral("读取当前设备状态失败"));
    return false;
  }
  const QString expected_serial =
      pending_action_->context.value(QStringLiteral("serial")).toString();
  if (!current.connected || qtext(current.serial) != expected_serial) {
    finish_pending_action(false, {},
                          QStringLiteral("设备已切换或断开，操作未执行，请重新发起"));
    return false;
  }

  const PendingAction action = *pending_action_;
  clear_pending_action(true);
  if (task_confirmation_step_ >= 0 &&
      task_confirmation_step_ < task_steps_.size()) {
    update_task_step(task_confirmation_step_, QStringLiteral("用户已确认"),
                     QStringLiteral("completed"));
  }
  if (!action_executor_) {
    if (!action.socket.isNull()) {
      respond_tool_error(action.socket, QStringLiteral("流光未配置动作执行器"));
    }
    return false;
  }
  QPointer<QTcpSocket> socket = action.socket;
  const QPointer<AiController> self(this);
  action_executor_(
      action.tool, action.arguments, action.context,
      [self, socket](bool ok, const QJsonObject& result, const QString& error) {
        if (self.isNull()) {
          return;
        }
        if (!socket.isNull()) {
          if (ok) {
            self->respond_tool_success(socket, result);
          } else {
            self->respond_tool_error(socket, error);
          }
        }
        self->append_log(ok ? QStringLiteral("AI 确认操作已完成")
                            : QStringLiteral("AI 确认操作失败：") + error);
      });
  return true;
}

void AiController::cancelAction(const QString& request_id) {
  if (!pending_action_.has_value() || pending_action_->id != request_id) {
    return;
  }
  if (task_confirmation_step_ >= 0 &&
      task_confirmation_step_ < task_steps_.size()) {
    update_task_step(task_confirmation_step_, QStringLiteral("用户已取消"),
                     QStringLiteral("error"));
  }
  append_log(QStringLiteral("AI 写操作已取消：%1").arg(pending_action_->tool));
  finish_pending_action(false, {}, QStringLiteral("用户取消了该操作，未执行"));
}

void AiController::append_task_step(const QString& title, const QString& detail,
                                    const QString& status) {
  QVariantMap step;
  step.insert(QStringLiteral("title"), title);
  step.insert(QStringLiteral("detail"), detail);
  step.insert(QStringLiteral("status"), status);
  task_steps_.append(step);
  emit taskStepsChanged();
}

void AiController::update_task_step(int index, const QString& detail,
                                    const QString& status) {
  if (index < 0 || index >= task_steps_.size()) {
    return;
  }
  QVariantMap step = task_steps_.at(index).toMap();
  if (!detail.isNull()) {
    step.insert(QStringLiteral("detail"), detail);
  }
  step.insert(QStringLiteral("status"), status);
  task_steps_[index] = step;
  emit taskStepsChanged();
}

void AiController::reset_task_steps() {
  task_steps_.clear();
  task_tool_steps_.clear();
  task_confirmation_step_ = -1;
  task_model_step_ = -1;
  task_answer_step_ = -1;
  emit taskStepsChanged();
}

void AiController::cancel() {
  if (!busy_) {
    return;
  }
  cancel_requested_ = true;
  if (action_canceller_) {
    action_canceller_();
  }
  if (process_ != nullptr && process_->state() != QProcess::NotRunning) {
    process_->kill();
    return;
  }
  finalize_run(-1, false);
}

void AiController::refreshRuntime() {
  emit runtimeChanged();
  emit stateChanged();
}

void AiController::set_plugin_message(const QString& message, bool error) {
  plugin_message_ = message;
  plugin_message_error_ = error;
}

void AiController::reload_plugin_list() {
  QVariantList list;
  try {
    const ft::ai::DshPluginListResult listed = ft::ai::list_profile_plugins(paths_);
    if (!listed.ok) {
      if (plugin_message_.isEmpty()) {
        set_plugin_message(qtext(listed.error), true);
      }
    } else {
      for (const ft::ai::DshPluginInfo& plugin : listed.plugins) {
        QVariantMap item;
        item.insert(QStringLiteral("name"), qtext(plugin.name));
        item.insert(QStringLiteral("title"),
                    qtext(plugin.title.empty() ? plugin.name : plugin.title));
        item.insert(QStringLiteral("version"), qtext(plugin.version));
        item.insert(QStringLiteral("description"), qtext(plugin.description));
        bool enabled = plugin.enabled;
        if (plugin.prompt) {
          enabled = ft::ai::assistant_prompt_active(
              paths_, ft::ai::effective_prompt_plugin_enabled(settings_));
        }
        item.insert(QStringLiteral("enabled"), enabled);
        item.insert(QStringLiteral("installed"), plugin.installed);
        item.insert(QStringLiteral("required"), plugin.required);
        item.insert(QStringLiteral("prompt"), plugin.prompt);
        item.insert(QStringLiteral("error"), qtext(plugin.error));
        bool locked = plugin.required;
        QString lock_reason = qtext(plugin.lock_reason);
        if (plugin.prompt && ft::ai::prompt_plugin_forced(settings_)) {
          locked = true;
          lock_reason = QStringLiteral("使用流光限额 API 时提示词插件强制开启");
        }
        item.insert(QStringLiteral("locked"), locked);
        item.insert(QStringLiteral("lockReason"), lock_reason);
        list.append(item);
      }
    }
  } catch (const std::exception& exception) {
    if (plugin_message_.isEmpty()) {
      set_plugin_message(
          QStringLiteral("读取 DSH 插件列表失败：") + QString::fromUtf8(exception.what()),
          true);
    }
  } catch (...) {
    if (plugin_message_.isEmpty()) {
      set_plugin_message(QStringLiteral("读取 DSH 插件列表失败"), true);
    }
  }
  plugins_ = std::move(list);
  emit pluginsChanged();
}

void AiController::refreshPlugins() {
  plugin_message_.clear();
  plugin_message_error_ = false;
  try {
    if (!busy_) {
      const ft::ai::ProfileResult profile = ft::ai::ensure_profile(paths_);
      if (!profile.ok) {
        set_plugin_message(qtext(profile.error), true);
      } else if (!profile.warning.empty()) {
        set_plugin_message(qtext(profile.warning), true);
      }
    }
  } catch (const std::exception& exception) {
    set_plugin_message(
        QStringLiteral("初始化 AI profile 失败：") + QString::fromUtf8(exception.what()),
        true);
  } catch (...) {
    set_plugin_message(QStringLiteral("初始化 AI profile 失败"), true);
  }
  reload_plugin_list();
  emit pluginsChanged();
}

void AiController::setPluginEnabled(const QString& name, bool enabled) {
  plugin_message_.clear();
  plugin_message_error_ = false;
  if (busy_) {
    set_plugin_message(QStringLiteral("正在回答，请等待完成或取消后再管理插件"), true);
    emit pluginsChanged();
    return;
  }
  const QString package = name.trimmed();
  if (package.isEmpty()) {
    set_plugin_message(QStringLiteral("插件名称不能为空"), true);
    emit pluginsChanged();
    return;
  }
  if (package == QStringLiteral("liuguang-dsh-assistant-prompt")) {
    setPromptPluginEnabled(enabled);
    if (!error_message_.isEmpty()) {
      set_plugin_message(error_message_, true);
    } else {
      set_plugin_message(enabled ? QStringLiteral("提示词插件已开启")
                                 : QStringLiteral("提示词插件已关闭，使用内置提示词"),
                         false);
    }
    reload_plugin_list();
    emit pluginsChanged();
    return;
  }
  const ft::ai::DshPluginResult result =
      ft::ai::set_dsh_plugin_enabled(paths_, bytes(package), enabled);
  if (!result.ok) {
    set_plugin_message(qtext(result.error), true);
    append_log(QStringLiteral("修改 DSH 插件失败：%1").arg(qtext(result.error)));
  } else {
    set_plugin_message((enabled ? QStringLiteral("已启用插件：")
                                : QStringLiteral("已禁用插件：")) +
                           package,
                       false);
    append_log((enabled ? QStringLiteral("已启用 DSH 插件：")
                        : QStringLiteral("已禁用 DSH 插件：")) +
               package);
  }
  reload_plugin_list();
  emit pluginsChanged();
}

void AiController::importPlugin(const QString& path) {
  plugin_message_.clear();
  plugin_message_error_ = false;
  if (busy_) {
    set_plugin_message(QStringLiteral("正在回答，请等待完成或取消后再导入插件"), true);
    emit pluginsChanged();
    return;
  }
  const QString local = local_path_from_argument(path).trimmed();
  if (local.isEmpty()) {
    set_plugin_message(QStringLiteral("请选择一个本地插件目录"), true);
    emit pluginsChanged();
    return;
  }
  const ft::ai::DshPluginResult result = ft::ai::import_dsh_plugin(
      paths_, platform::path_from_utf8(bytes(local)));
  if (!result.ok) {
    set_plugin_message(qtext(result.error), true);
    append_log(QStringLiteral("导入 DSH 插件失败：%1").arg(qtext(result.error)));
  } else {
    const QString name = qtext(result.name);
    set_plugin_message(QStringLiteral("已导入并启用插件：%1（下一次 AI 请求时生效）")
                           .arg(name),
                       false);
    append_log(QStringLiteral("已导入 DSH 插件：%1").arg(name));
  }
  reload_plugin_list();
  emit pluginsChanged();
}

void AiController::clearError() {
  if (!error_message_.isEmpty()) {
    set_error({});
  }
}

void AiController::fetchModels(const QString& base_url, const QString& api_key) {
  if (settings_.api_source == ft::ai::ApiSource::OfficialQuota) {
    refreshOfficial();
    return;
  }
  if (network_ == nullptr) {
    network_ = new QNetworkAccessManager(this);
  }
  QString key = api_key.trimmed();
  if (key.isEmpty()) {
    key = qtext(ft::ai::read_api_key(paths_));
  }
  if (key.isEmpty()) {
    ++model_fetch_generation_;
    if (model_reply_ != nullptr) {
      disconnect(model_reply_, nullptr, this, nullptr);
      model_reply_->abort();
      model_reply_->deleteLater();
      model_reply_ = nullptr;
    }
    fetching_models_ = false;
    fetched_models_.clear();
    model_fetch_failed_ = true;
    model_fetch_message_ = QStringLiteral("请先填写 API Key 再获取模型列表");
    emit modelFetchChanged();
    return;
  }

  const std::string base = bytes(base_url.trimmed());
  const QString endpoint = qtext(ft::ai::models_endpoint(base));
  const QUrl url(endpoint);
  if (!url.isValid() || (url.scheme() != QStringLiteral("http") &&
                         url.scheme() != QStringLiteral("https")) ||
      url.host().isEmpty()) {
    ++model_fetch_generation_;
    if (model_reply_ != nullptr) {
      disconnect(model_reply_, nullptr, this, nullptr);
      model_reply_->abort();
      model_reply_->deleteLater();
      model_reply_ = nullptr;
    }
    fetching_models_ = false;
    fetched_models_.clear();
    model_fetch_failed_ = true;
    model_fetch_message_ = QStringLiteral("Base URL 无效，无法获取模型列表");
    emit modelFetchChanged();
    return;
  }
  if (fetching_models_ && model_fetch_url_ == endpoint && model_fetch_key_ == key) {
    return;
  }

  ++model_fetch_generation_;
  if (model_reply_ != nullptr) {
    disconnect(model_reply_, nullptr, this, nullptr);
    model_reply_->abort();
    model_reply_->deleteLater();
    model_reply_ = nullptr;
  }
  fetched_models_.clear();
  fetching_models_ = true;
  model_fetch_failed_ = false;
  model_fetch_message_ = QStringLiteral("正在获取模型列表…");
  model_fetch_url_ = endpoint;
  model_fetch_key_ = key;
  emit modelFetchChanged();

  QNetworkRequest request{QUrl(endpoint)};
  request.setRawHeader("Authorization", "Bearer " + key.toUtf8());
  request.setRawHeader("Accept", "application/json");
  request.setRawHeader("User-Agent", "Liuguang-AI");
  QNetworkReply* reply = network_->get(request);
  model_reply_ = reply;
  const quint64 generation = model_fetch_generation_;
  QTimer::singleShot(15000, reply, [reply] {
    if (reply != nullptr && reply->isRunning()) {
      reply->setProperty("liuguang-timeout", true);
      reply->abort();
    }
  });
  connect(reply, &QNetworkReply::finished, this,
          [this, reply, generation, endpoint, key] {
            if (generation != model_fetch_generation_ || reply == nullptr) {
              return;
            }
            const auto cleanup = [this, reply] {
              if (model_reply_ == reply) {
                model_reply_ = nullptr;
              }
              reply->deleteLater();
            };
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            const bool timed_out = reply->property("liuguang-timeout").toBool();
            const QNetworkReply::NetworkError network_error = reply->error();
            const QString network_error_text = reply->errorString();
            const auto redact_key = [&key](QString message) {
              if (!key.isEmpty()) {
                message.replace(key, QStringLiteral("***"));
              }
              return message;
            };
            fetching_models_ = false;
            model_fetch_url_.clear();
            model_fetch_key_.clear();

            if (timed_out) {
              model_fetch_failed_ = true;
              model_fetch_message_ = QStringLiteral("获取模型列表超时，请检查网络或手动填写模型");
              cleanup();
              emit modelFetchChanged();
              return;
            }
            if (status < 200 || status >= 300) {
              model_fetch_failed_ = true;
              if (status == 0 && network_error != QNetworkReply::NoError) {
                model_fetch_message_ =
                    redact_key(QStringLiteral("无法连接模型服务：") + network_error_text);
              } else {
                model_fetch_message_ = redact_key(
                    qtext(ft::ai::model_list_http_error(status, body.toStdString())));
              }
              cleanup();
              emit modelFetchChanged();
              return;
            }
            if (body.size() > kMaxModelListBytes) {
              model_fetch_failed_ = true;
              model_fetch_message_ = QStringLiteral("模型列表响应过大，已拒绝解析");
              cleanup();
              emit modelFetchChanged();
              return;
            }
            const ft::ai::ModelListResult parsed =
                ft::ai::parse_model_list(body.toStdString());
            if (!parsed.ok) {
              model_fetch_failed_ = true;
              model_fetch_message_ = redact_key(
                  QStringLiteral("模型列表解析失败：") + qtext(parsed.error));
              cleanup();
              emit modelFetchChanged();
              return;
            }
            fetched_models_.clear();
            for (const std::string& model : parsed.models) {
              fetched_models_.append(qtext(model));
            }
            model_fetch_failed_ = false;
            model_fetch_message_ =
                QStringLiteral("已获取 %1 个模型").arg(fetched_models_.size());
            cleanup();
            emit modelFetchChanged();
          });
}

QVariantList AiController::markdownBlocks(const QString& text) const {
  QVariantList blocks;
  for (const ft::ai::MarkdownBlock& block :
       ft::ai::parse_markdown_blocks(bytes(text))) {
    QVariantMap item;
    switch (block.kind) {
      case ft::ai::MarkdownBlockKind::Blank:
        item.insert(QStringLiteral("kind"), QStringLiteral("blank"));
        break;
      case ft::ai::MarkdownBlockKind::Paragraph:
        item.insert(QStringLiteral("kind"), QStringLiteral("paragraph"));
        break;
      case ft::ai::MarkdownBlockKind::Heading:
        item.insert(QStringLiteral("kind"), QStringLiteral("heading"));
        break;
      case ft::ai::MarkdownBlockKind::ListItem:
        item.insert(QStringLiteral("kind"), QStringLiteral("list"));
        break;
      case ft::ai::MarkdownBlockKind::Code:
        item.insert(QStringLiteral("kind"), QStringLiteral("code"));
        break;
    }
    item.insert(QStringLiteral("text"), qtext(block.text));
    item.insert(QStringLiteral("level"), block.level);
    item.insert(QStringLiteral("ordered"), block.ordered);
    item.insert(QStringLiteral("marker"), qtext(block.marker));
    item.insert(QStringLiteral("language"), qtext(block.language));
    item.insert(QStringLiteral("closed"), block.closed);
    blocks.append(item);
  }
  return blocks;
}

QString AiController::renderInlineMarkdown(const QString& text,
                                           const QColor& link_color,
                                           const QColor& code_background,
                                           const QColor& code_color) const {
  const auto css_color = [](const QColor& color) -> std::string {
    if (color.alpha() == 255) {
      return color.name(QColor::HexRgb).toStdString();
    }
    return "rgba(" + std::to_string(color.red()) + "," +
           std::to_string(color.green()) + "," + std::to_string(color.blue()) +
           "," + QString::number(color.alphaF(), 'f', 2).toStdString() + ")";
  };
  ft::ai::InlineMarkdownStyle style;
  style.link_color = css_color(link_color);
  style.code_background = css_color(code_background);
  style.code_color = css_color(code_color);
  return qtext(ft::ai::render_inline_markdown(bytes(text), style));
}

bool AiController::copyToClipboard(const QString& text) const {
  if (QGuiApplication::clipboard() == nullptr) {
    return false;
  }
  QGuiApplication::clipboard()->setText(text);
  return true;
}

bool AiController::openExternalLink(const QString& value) const {
  const QUrl url(value.trimmed());
  if (!url.isValid() ||
      (url.scheme() != QStringLiteral("http") &&
       url.scheme() != QStringLiteral("https")) ||
      url.host().isEmpty()) {
    const_cast<AiController*>(this)->set_error(
        QStringLiteral("只允许打开 http/https 链接"));
    return false;
  }
  #if defined(Q_OS_LINUX)
    if (QProcess::startDetached(QStringLiteral("firefox"),QStringList{url.toString()}))
      return true;
  #endif
    return QDesktopServices::openUrl(url);
}

void AiController::set_error(const QString& message) {
  if (error_message_ == message) {
    return;
  }
  error_message_ = message;
  emit errorChanged();
  emit stateChanged();
}

void AiController::append_log(const QString& line) {
  if (line.isEmpty()) {
    return;
  }
  const QString safe_line = redact_text(line);
  if (log_sink_) {
    log_sink_(safe_line);
  }
  const QString log_path = qtext(platform::path_to_utf8(paths_.ai_log_file()));
  QDir().mkpath(qtext(platform::path_to_utf8(paths_.ai_log_file().parent_path())));
  QFile file(log_path);
  if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
    const QString stamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    file.write(QStringLiteral("[%1] %2\n").arg(stamp, safe_line).toUtf8());
  }
}

QString AiController::redact_text(const QString& input) const {
  const std::string stored_key = ft::ai::read_api_key(paths_);
  const std::string token = bytes(bridge_token_);
  std::vector<std::string_view> secrets;
  std::string current_key = bytes(current_api_key_);
  if (!stored_key.empty()) {
    secrets.push_back(stored_key);
  }
  if (!current_key.empty() && current_key != stored_key) {
    secrets.push_back(current_key);
  }
  if (!token.empty()) {
    secrets.push_back(token);
  }
  const std::string value = bytes(input);
  QString cleaned = qtext(ft::ai::redact_secrets(value, secrets));
  // User-visible logs/errors name the embedded runtime "AI 运行时". Internal
  // package names and paths are intentionally left untouched.
  static const QRegularExpression runtime_name(QStringLiteral("\\bDSH\\b"));
  cleaned.replace(runtime_name, QStringLiteral("AI 运行时"));
  return cleaned;
}

void AiController::write_tool_record(const QByteArray& line) {
  QDir().mkpath(qtext(platform::path_to_utf8(paths_.tool_log_file().parent_path())));
  QFile file(qtext(platform::path_to_utf8(paths_.tool_log_file())));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
    append_log(QStringLiteral("AI 工具日志写入失败：%1").arg(file.errorString()));
    return;
  }
  file.write(line);
  file.write("\n");
}

void AiController::log_tool_event(const ft::ai::Event& event) {
  const bool call = event.kind == ft::ai::EventKind::ToolCall;
  QJsonObject record;
  record.insert(QStringLiteral("time"),
                QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
  record.insert(QStringLiteral("kind"),
                call ? QStringLiteral("tool_call") : QStringLiteral("tool_result"));
  record.insert(QStringLiteral("callId"), qtext(event.call_id));
  if (call) {
    record.insert(QStringLiteral("tool"), qtext(event.tool));
    QJsonParseError parse_error;
    const QJsonDocument input = QJsonDocument::fromJson(
        QByteArray::fromStdString(event.input), &parse_error);
    if (parse_error.error == QJsonParseError::NoError && !input.isNull()) {
      if (input.isObject()) {
        record.insert(QStringLiteral("input"), input.object());
      } else if (input.isArray()) {
        record.insert(QStringLiteral("input"), input.array());
      } else {
        record.insert(QStringLiteral("input"), redact_text(qtext(event.input)));
      }
    } else {
      record.insert(QStringLiteral("input"), redact_text(qtext(event.input)));
    }
    append_log(QStringLiteral("AI 工具调用：%1").arg(qtext(event.tool)));
  } else {
    record.insert(QStringLiteral("status"), qtext(event.status));
    // Keep the complete raw output in the local audit log. The UI only shows a
    // short summary and folds the raw output into the details panel.
    record.insert(QStringLiteral("result"), redact_text(qtext(event.result)));
    if (!event.error.empty()) {
      record.insert(QStringLiteral("error"), redact_text(qtext(event.error)));
    }
    append_log(QStringLiteral("AI 工具结果：%1（%2）")
                   .arg(qtext(event.call_id), qtext(event.status)));
  }
  write_tool_record(QJsonDocument(record).toJson(QJsonDocument::Compact));
}

bool AiController::start_bridge() {
  if (bridge_ != nullptr && bridge_->isListening()) {
    return true;
  }
  if (bridge_ == nullptr) {
    bridge_ = new QTcpServer(this);
    connect(bridge_, &QTcpServer::newConnection, this,
            [this] { handle_new_bridge_connection(); });
  }
  if (bridge_token_.isEmpty()) {
    QByteArray raw(32, '\0');
    for (int index = 0; index < raw.size(); ++index) {
      raw[index] = static_cast<char>(QRandomGenerator::system()->bounded(256));
    }
    bridge_token_ = QString::fromLatin1(raw.toHex());
  }
  if (!bridge_->listen(QHostAddress::LocalHost, 0)) {
    set_error(QStringLiteral("无法启动本地 AI 工具桥：") + bridge_->errorString());
    return false;
  }
  return true;
}

void AiController::stop_bridge() {
  if (bridge_ != nullptr) {
    bridge_->close();
    bridge_->deleteLater();
    bridge_ = nullptr;
  }
  bridge_buffers_.clear();
  bridge_token_.clear();
}

void AiController::handle_new_bridge_connection() {
  while (bridge_ != nullptr && bridge_->hasPendingConnections()) {
    QTcpSocket* socket = bridge_->nextPendingConnection();
    if (socket == nullptr) {
      continue;
    }
    bridge_buffers_.insert(socket, QByteArray());
    connect(socket, &QTcpSocket::readyRead, this,
            [this, socket] { handle_bridge_ready_read(socket); });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
      bridge_buffers_.remove(socket);
      socket->deleteLater();
    });
  }
}

void AiController::handle_bridge_ready_read(QTcpSocket* socket) {
  if (socket == nullptr) {
    return;
  }
  auto found = bridge_buffers_.find(socket);
  if (found == bridge_buffers_.end()) {
    socket->readAll();
    return;
  }
  found.value().append(socket->readAll());
  const QByteArray data = found.value();

  const qsizetype header_end = data.indexOf("\r\n\r\n");
  if (header_end < 0) {
    if (data.size() > kMaxBridgeHeader) {
      bridge_buffers_.remove(socket);
      respond_bridge(socket, 431, error_body(QStringLiteral("请求头过大")));
    }
    return;
  }
  if (header_end > kMaxBridgeHeader) {
    bridge_buffers_.remove(socket);
    respond_bridge(socket, 431, error_body(QStringLiteral("请求头过大")));
    return;
  }

  const QByteArray head = data.left(header_end);
  const QList<QByteArray> lines = head.split('\n');
  if (lines.isEmpty()) {
    bridge_buffers_.remove(socket);
    respond_bridge(socket, 400, error_body(QStringLiteral("请求格式无效")));
    return;
  }
  QList<QByteArray> request_line = lines.at(0).trimmed().split(' ');
  if (request_line.size() < 3 || request_line.at(0) != "POST" ||
      request_line.at(1) != "/tool") {
    bridge_buffers_.remove(socket);
    if (request_line.size() >= 2 && request_line.at(1) != "/tool") {
      respond_bridge(socket, 404, error_body(QStringLiteral("未找到该接口")));
    } else {
      respond_bridge(socket, 405, error_body(QStringLiteral("只支持 POST /tool")));
    }
    return;
  }

  QHash<QByteArray, QByteArray> headers;
  for (qsizetype index = 1; index < lines.size(); ++index) {
    QByteArray line = lines.at(index);
    if (line.endsWith('\r')) {
      line.chop(1);
    }
    const qsizetype colon = line.indexOf(':');
    if (colon <= 0) {
      continue;
    }
    headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
  }
  if (!validate_bridge_token(headers.value(ft::ai::kBridgeTokenHeader))) {
    bridge_buffers_.remove(socket);
    respond_bridge(socket, 401, error_body(QStringLiteral("工具桥令牌无效")));
    return;
  }

  const QByteArray length_value = headers.value("content-length", "0");
  bool ok = false;
  const qlonglong content_length = length_value.toLongLong(&ok);
  if (!ok || content_length < 0) {
    bridge_buffers_.remove(socket);
    respond_bridge(socket, 400, error_body(QStringLiteral("Content-Length 无效")));
    return;
  }
  if (content_length > kMaxBridgeBody) {
    bridge_buffers_.remove(socket);
    respond_bridge(socket, 413, error_body(QStringLiteral("请求体过大")));
    return;
  }
  const qsizetype body_start = header_end + 4;
  if (data.size() < body_start + content_length) {
    return;
  }
  const QByteArray body = data.mid(body_start, content_length);
  bridge_buffers_.remove(socket);

  QJsonParseError parse_error;
  const QJsonDocument document = QJsonDocument::fromJson(body, &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
    respond_bridge(socket, 400, error_body(QStringLiteral("请求体不是有效的 JSON 对象")));
    return;
  }
  const QJsonObject request = document.object();
  const QString tool = request.value(QStringLiteral("tool")).toString();
  if (!ft::ai::is_allowed_tool(bytes(tool))) {
    respond_bridge(socket, 400, error_body(QStringLiteral("工具不在流光白名单中")));
    return;
  }
  QJsonObject arguments;
  const QJsonValue arguments_value = request.value(QStringLiteral("arguments"));
  if (!arguments_value.isUndefined()) {
    if (!arguments_value.isObject()) {
      respond_bridge(socket, 400, error_body(QStringLiteral("arguments 必须是对象")));
      return;
    }
    arguments = arguments_value.toObject();
  }
  if (ft::ai::is_action_tool(bytes(tool))) {
    begin_action(socket, tool, arguments);
    return;
  }
  if (!handle_read_tool(socket, tool, arguments)) {
    respond_bridge(socket, 400, error_body(QStringLiteral("未知的流光工具")));
  }
}

bool AiController::validate_bridge_token(const QByteArray& value) const {
  if (bridge_token_.isEmpty()) {
    return false;
  }
  const std::string_view provided(value.data(), static_cast<std::size_t>(value.size()));
  const std::string expected = bytes(bridge_token_);
  return ft::ai::constant_time_equals(provided, expected);
}

void AiController::respond_bridge(QTcpSocket* socket, int status, const QByteArray& body) {
  if (socket == nullptr) {
    return;
  }
  QByteArray response;
  response += "HTTP/1.1 " + QByteArray::number(status) + " " + http_reason(status) + "\r\n";
  response += "Content-Type: application/json; charset=utf-8\r\n";
  response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
  response += "Connection: close\r\n\r\n";
  response += body;
  socket->write(response);
  socket->flush();
  socket->disconnectFromHost();
}

void AiController::respond_tool_success(QTcpSocket* socket, const QJsonObject& result) {
  QJsonObject response;
  response.insert(QStringLiteral("ok"), true);
  response.insert(QStringLiteral("result"), result);
  respond_bridge(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
}

void AiController::respond_tool_error(QTcpSocket* socket, const QString& message) {
  respond_bridge(socket, 400, error_body(message));
}

QVariantMap AiController::device_snapshot_map(const ft::ai::DeviceSnapshot& snapshot) const {
  QVariantMap map;
  map.insert(QStringLiteral("connected"), snapshot.connected);
  map.insert(QStringLiteral("serial"), qtext(snapshot.serial));
  map.insert(QStringLiteral("model"), qtext(snapshot.model));
  map.insert(QStringLiteral("codename"), qtext(snapshot.codename));
  map.insert(QStringLiteral("android"), qtext(snapshot.android_version));
  map.insert(QStringLiteral("build"), qtext(snapshot.build));
  map.insert(QStringLiteral("ab_slot"), qtext(snapshot.ab_slot));
  map.insert(QStringLiteral("unlocked"), qtext(snapshot.unlocked));
  map.insert(QStringLiteral("mode"), qtext(snapshot.mode));
  map.insert(QStringLiteral("state"), qtext(snapshot.state));
  map.insert(QStringLiteral("captured_at"), qtext(snapshot.captured_at));
  return map;
}

void AiController::start_process(const QString& prompt, const std::string& api_key) {
  if (process_ == nullptr || bridge_ == nullptr) {
    finalize_run(-1, false, QStringLiteral("AI 运行时尚未准备好"));
    return;
  }
  const std::string bridge_url =
      "http://127.0.0.1:" + std::to_string(bridge_->serverPort());
  const ft::ai::DshEnvironment env_spec = ft::ai::build_dsh_environment(
      paths_, bridge_url, bytes(bridge_token_), api_key, settings_.access_level);
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  for (const std::string& name : env_spec.unset) {
    environment.remove(qtext(name));
  }
  for (const auto& [name, value] : env_spec.set) {
    environment.insert(qtext(name), qtext(value));
  }

  const std::vector<std::string> argv =
      ft::ai::build_dsh_argv(paths_, !conversation_.session_id().empty(),
                             conversation_.session_id(), settings_.access_level);
  if (argv.empty()) {
    finalize_run(-1, false, QStringLiteral("AI 运行时启动参数为空"));
    return;
  }
  QString program = qtext(argv[0]);
  QStringList arguments;
  for (std::size_t index = 1; index < argv.size(); ++index) {
    arguments.append(qtext(argv[index]));
  }
  process_->setProgram(program);
  process_->setArguments(arguments);
  process_->setWorkingDirectory(qtext(platform::path_to_utf8(paths_.workspace_dir())));
  process_->setProcessEnvironment(environment);
  pending_task_ = prompt;
  process_->start();
}

void AiController::process_stdout_line(const QByteArray& line) {
  if (line.trimmed().isEmpty()) {
    return;
  }
  const ft::ai::Event event = ft::ai::parse_event_line(
      std::string_view(line.constData(), static_cast<std::size_t>(line.size())));
  if (event.kind == ft::ai::EventKind::Invalid) {
    append_log(QStringLiteral("忽略 AI 运行时无法解析的输出：") +
               redact_text(qtext(event.raw)));
    return;
  }
  if (event.kind == ft::ai::EventKind::Unknown) {
    return;
  }

  const QString previous_session = qtext(conversation_.session_id());
  if (event.kind == ft::ai::EventKind::ToolCall ||
      event.kind == ft::ai::EventKind::ToolResult) {
    log_tool_event(event);
  } else if (event.kind == ft::ai::EventKind::Error) {
    append_log(QStringLiteral("AI 运行时错误：") + redact_text(qtext(event.text)));
  }
  conversation_.apply(event);
  switch (event.kind) {
    case ft::ai::EventKind::ToolCall: {
      if (task_model_step_ >= 0) {
        update_task_step(task_model_step_, QStringLiteral("正在调用工具"),
                         QStringLiteral("running"));
      }
      const ft::ai::ToolSummary summary = ft::ai::summarize_tool_call(
          event.tool, event.input, "", "running", "");
      const int index = static_cast<int>(task_steps_.size());
      append_task_step(QStringLiteral("调用 ") + qtext(ft::ai::tool_display_name(event.tool)),
                       qtext(summary.summary), QStringLiteral("running"));
      if (!event.call_id.empty()) {
        task_tool_steps_.insert(qtext(event.call_id), index);
      }
      break;
    }
    case ft::ai::EventKind::ToolResult: {
      const auto found = task_tool_steps_.find(qtext(event.call_id));
      const ft::ai::ChatMessage* message = nullptr;
      for (const ft::ai::ChatMessage& candidate : conversation_.messages()) {
        if (candidate.role == ft::ai::ChatRole::Tool &&
            candidate.call_id == event.call_id) {
          message = &candidate;
          break;
        }
      }
      if (message != nullptr) {
        const ft::ai::ToolSummary summary = ft::ai::summarize_tool_call(
            message->tool, message->input, message->result, message->status,
            message->error);
        if (found != task_tool_steps_.end()) {
          update_task_step(found.value(), qtext(summary.summary),
                           summary.failed ? QStringLiteral("error")
                                          : QStringLiteral("completed"));
        }
        if (summary.failed &&
            summary.summary.find("取消") == std::string::npos) {
          // A non-modal prompt in Main offers to build a local diagnostics
          // bundle. User-cancelled operations are not failures worth packaging.
          const QString detail = qtext(event.result.empty() ? event.error : event.result);
          emit diagnosticsSuggested(qtext(message->tool), qtext(message->input),
                                    detail, qtext(summary.summary));
        }
      }
      break;
    }
    case ft::ai::EventKind::Final: {
      if (task_model_step_ >= 0) {
        update_task_step(task_model_step_, QStringLiteral("已生成工具调用与回答"),
                         QStringLiteral("completed"));
      }
      if (task_answer_step_ < 0) {
        task_answer_step_ = static_cast<int>(task_steps_.size());
        append_task_step(QStringLiteral("生成回答"), QStringLiteral("回答完成"),
                         QStringLiteral("completed"));
      }
      break;
    }
    default:
      break;
  }
  if (qtext(conversation_.session_id()) != previous_session) {
    emit sessionChanged();
  }
  switch (event.kind) {
    case ft::ai::EventKind::Text:
    case ft::ai::EventKind::ToolCall:
    case ft::ai::EventKind::ToolResult:
    case ft::ai::EventKind::Final:
      emit messagesChanged();
      break;
    default:
      break;
  }
}

void AiController::process_stderr_buffer() {
  if (stderr_buffer_.size() > kMaxStderrBuffer) {
    stderr_buffer_.remove(0, stderr_buffer_.size() - kMaxStderrBuffer);
  }
}

void AiController::finalize_run(int exit_code, bool crashed, const QString& start_error) {
  if (!run_active_) {
    return;
  }
  run_active_ = false;
  if (action_canceller_) {
    action_canceller_();
  }
  if (pending_action_.has_value()) {
    finish_pending_action(false, {},
                          QStringLiteral("AI 请求已结束，操作未执行"));
  }
  const bool canceled = cancel_requested_;
  const QString runner_error = qtext(conversation_.runner_error());
  const QString stderr_text = redact_text(
      QString::fromUtf8(stderr_buffer_.constData(), stderr_buffer_.size()).trimmed());

  QString failure;
  if (canceled) {
    failure = QStringLiteral("已取消本次请求");
  } else if (!start_error.isEmpty()) {
    failure = redact_text(start_error);
  } else if (crashed || exit_code != 0) {
    failure = QStringLiteral("AI 运行时失败（退出码 %1）").arg(exit_code);
    if (!runner_error.isEmpty()) {
      failure += QStringLiteral("：") + redact_text(runner_error);
    } else if (!stderr_text.isEmpty()) {
      failure += QStringLiteral("：") + tail_text(stderr_text, 1200);
    }
  } else if (!conversation_.final_received()) {
    failure = QStringLiteral("AI 运行时没有返回最终回答");
    if (!runner_error.isEmpty()) {
      failure += QStringLiteral("：") + redact_text(runner_error);
    } else if (!stderr_text.isEmpty()) {
      failure += QStringLiteral("：") + tail_text(stderr_text, 1200);
    }
  } else if (conversation_.final_text().empty()) {
    bool has_assistant_text = false;
    for (const ft::ai::ChatMessage& message : conversation_.messages()) {
      if (message.role == ft::ai::ChatRole::Assistant && !message.text.empty()) {
        has_assistant_text = true;
        break;
      }
    }
    if (!has_assistant_text) {
      failure = QStringLiteral("模型没有返回可显示的回答");
      if (!stderr_text.isEmpty()) {
        failure += QStringLiteral("：") + tail_text(stderr_text, 1200);
      }
    }
  }

  if (failure.isEmpty() && !conversation_.final_reason().empty() &&
      conversation_.final_reason() != "completed") {
    failure = QStringLiteral("AI 运行时回答未正常完成（%1）")
                  .arg(qtext(conversation_.final_reason()));
  }

  if (!failure.isEmpty() && !canceled && official_ != nullptr &&
      settings_.api_source == ft::ai::ApiSource::OfficialQuota) {
    const std::string failure_text = bytes(failure);
    if (ft::ai::text_indicates_token_invalid(failure_text)) {
      const QString message =
          QStringLiteral("官方设备令牌已失效，请在 AI 助手设置面板的“账号与额度”中重新注册设备；") +
          officialLoginPrompt();
      official_->markTokenInvalid(message);
      failure = message;
    } else if (ft::ai::text_indicates_quota_exhausted(failure_text)) {
      failure = QStringLiteral("官方额度已用尽：") + failure;
      if (official_->hasMe() && official_->me().account.bound) {
        failure += QStringLiteral("；请等待额度重置后重试");
      } else {
        failure += QStringLiteral("；") + officialLoginPrompt();
      }
      official_->fetchMe();
    } else if (ft::ai::text_indicates_login_required(failure_text)) {
      failure = QStringLiteral("官方服务要求先登录 GitHub：") + officialLoginPrompt();
      official_->fetchMe();
    } else if (ft::ai::text_indicates_rate_limited(failure_text)) {
      failure = QStringLiteral("官方请求被限流：") + failure;
    } else if (ft::ai::text_indicates_upstream_unconfigured(failure_text)) {
      failure = QStringLiteral(
          "流光限额服务尚未配置上游模型（upstream_not_configured）");
    } else if (ft::ai::text_indicates_network_failure(failure_text)) {
      failure = QStringLiteral("无法连接流光限额服务：") + failure;
    }
  }

  if (!failure.isEmpty()) {
    failure = tail_text(failure, 2000);
    set_error(failure);
    append_log(QStringLiteral("AI 请求失败：") + failure);
  } else {
    set_error({});
  }
  for (int index = 0; index < task_steps_.size(); ++index) {
    const QVariantMap step = task_steps_.at(index).toMap();
    const QString status = step.value(QStringLiteral("status")).toString();
    if (status == QStringLiteral("running") ||
        (status == QStringLiteral("pending") && !failure.isEmpty())) {
      update_task_step(index,
                       canceled ? QStringLiteral("已取消")
                                : (failure.isEmpty() ? QStringLiteral("已完成")
                                                     : QStringLiteral("未完成")),
                       canceled || !failure.isEmpty() ? QStringLiteral("error")
                                                      : QStringLiteral("completed"));
    }
  }
  clear_process_buffers();
  pending_task_.clear();
  current_api_key_.clear();
  cancel_requested_ = false;
  busy_ = false;
  emit busyChanged();
  emit stateChanged();
  emit messagesChanged();
  refreshSessions();
}

void AiController::clear_process_buffers() {
  stdout_buffer_.clear();
  stderr_buffer_.clear();
}

}  // namespace ft::gui
