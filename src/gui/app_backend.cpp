#include "gui/app_backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSettings>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
#include "core/version.h"
#include "ai/ai_device_book.h"
#include "ai/ai_diagnostics.h"
#include "ai/ai_recipe.h"
#include "ai/ai_redaction.h"
#include "ai/ai_share.h"
#include "ai/ai_tool_summary.h"
#include "gui/ai_official_client.h"
#include "gui/device_poll_policy.h"
#include "platform/host.h"
#include "services/backup_service.h"
#include "services/device_info_service.h"
#include "services/device_metrics_service.h"
#include "services/device_service.h"
#include "services/flash_service.h"
#include "services/operation_process.h"

namespace ft::gui {
namespace {

QString text(std::string_view value) {
  if (value.empty()) {
    return {};
  }
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString text(const std::string& value) { return text(std::string_view(value)); }

QString path_text(const std::filesystem::path& path) {
  return text(platform::path_to_utf8(path));
}

QString format_gb(std::uint64_t bytes) {
  constexpr double kGibibyte = 1024.0 * 1024.0 * 1024.0;
  QString value = QString::number(static_cast<double>(bytes) / kGibibyte, 'f', 2);
  while (value.endsWith(QLatin1Char('0'))) {
    value.chop(1);
  }
  if (value.endsWith(QLatin1Char('.'))) {
    value.chop(1);
  }
  return value;
}

std::string bytes(const QString& value) { return value.toUtf8().toStdString(); }

QString error_text(const core::Error& error) {
  QString message = text(error.message);
  if (!error.hint.empty()) {
    message += QStringLiteral("（") + text(error.hint) + QStringLiteral("）");
  }
  return message;
}

QString action_label_zh(std::string_view action) {
  if (action == "backup") {
    return QStringLiteral("备份");
  }
  if (action == "flash") {
    return QStringLiteral("刷入");
  }
  if (action == "erase") {
    return QStringLiteral("擦除");
  }
  if (action == "reboot" || action == "fastboot") {
    return QStringLiteral("重启");
  }
  if (action == "restore") {
    return QStringLiteral("恢复");
  }
  if (action == "verify") {
    return QStringLiteral("校验");
  }
  return text(action);
}

QString result_label_zh(std::string_view result) {
  if (result == "success") {
    return QStringLiteral("成功");
  }
  if (result == "failed") {
    return QStringLiteral("失败");
  }
  if (result == "cancelled") {
    return QStringLiteral("已取消");
  }
  if (result == "demo") {
    return QStringLiteral("演示");
  }
  return text(result);
}

QString parameters_text(const nlohmann::json& parameters) {
  if (!parameters.is_object() || parameters.empty()) {
    return {};
  }
  QStringList parts;
  for (auto iterator = parameters.begin(); iterator != parameters.end(); ++iterator) {
    QString value;
    if (iterator.value().is_string()) {
      value = text(iterator.value().get<std::string>());
    } else {
      value = text(iterator.value().dump());
    }
    parts.append(text(iterator.key()) + QStringLiteral("=") + value);
  }
  return parts.join(QStringLiteral(" · "));
}

nlohmann::json qjson_to_nlohmann(const QJsonDocument& document) {
  const QByteArray encoded = document.toJson(QJsonDocument::Compact);
  try {
    return nlohmann::json::parse(encoded.toStdString());
  } catch (const std::exception&) {
    return nlohmann::json::array();
  }
}

QString safe_file_component(const QString& value) {
  QString safe;
  for (const QChar character : value) {
    safe.append(character.isLetterOrNumber() || character == QLatin1Char('-') ||
                            character == QLatin1Char('_') || character == QLatin1Char('.')
                        ? character
                        : QLatin1Char('_'));
  }
  return safe;
}

QString state_label(domain::DeviceState state) {
  switch (state) {
    case domain::DeviceState::Offline:
      return QStringLiteral("离线");
    case domain::DeviceState::Unauthorized:
      return QStringLiteral("未授权");
    case domain::DeviceState::Authorizing:
      return QStringLiteral("授权中");
    case domain::DeviceState::AdbDevice:
      return QStringLiteral("ADB 设备");
    case domain::DeviceState::Recovery:
      return QStringLiteral("Recovery");
    case domain::DeviceState::Sideload:
      return QStringLiteral("Sideload");
    case domain::DeviceState::Fastboot:
      return QStringLiteral("Fastboot");
    case domain::DeviceState::Fastbootd:
      return QStringLiteral("FastbootD");
    case domain::DeviceState::Host:
      return QStringLiteral("Host");
    case domain::DeviceState::Unknown:
      return QStringLiteral("未知");
  }
  return QStringLiteral("未知");
}

QString state_tone(domain::DeviceState state) {
  switch (state) {
    case domain::DeviceState::AdbDevice:
    case domain::DeviceState::Recovery:
    case domain::DeviceState::Sideload:
    case domain::DeviceState::Fastboot:
    case domain::DeviceState::Fastbootd:
      return QStringLiteral("normal");
    case domain::DeviceState::Offline:
    case domain::DeviceState::Unauthorized:
    case domain::DeviceState::Authorizing:
    case domain::DeviceState::Unknown:
      return QStringLiteral("warning");
    case domain::DeviceState::Host:
      return QStringLiteral("muted");
  }
  return QStringLiteral("muted");
}

QString reboot_label(domain::RebootTarget target) {
  switch (target) {
    case domain::RebootTarget::System:
      return QStringLiteral("系统");
    case domain::RebootTarget::Recovery:
      return QStringLiteral("Recovery");
    case domain::RebootTarget::Bootloader:
      return QStringLiteral("Fastboot");
    case domain::RebootTarget::Fastbootd:
      return QStringLiteral("FastbootD");
    case domain::RebootTarget::Edl:
      return QStringLiteral("EDL");
  }
  return QStringLiteral("设备");
}

bool truthy(const QString& value) {
  const QString lowered = value.trimmed().toLower();
  return lowered == QStringLiteral("yes") || lowered == QStringLiteral("true") ||
         lowered == QStringLiteral("1") || lowered == QStringLiteral("on") ||
         lowered == QStringLiteral("enabled");
}

void set_selinux_security(const QString& raw, QString* value, QString* tone) {
  const QString lowered = raw.trimmed().toLower();
  if (lowered == QStringLiteral("enforcing")) {
    *value = QStringLiteral("SELinux 严格模式");
    *tone = QStringLiteral("normal");
    return;
  }
  if (lowered == QStringLiteral("permissive")) {
    *value = QStringLiteral("SELinux 宽容模式");
    *tone = QStringLiteral("warning");
    return;
  }
  if (lowered == QStringLiteral("disabled")) {
    *value = QStringLiteral("SELinux 已禁用");
    *tone = QStringLiteral("warning");
    return;
  }
  *value = QStringLiteral("SELinux %1").arg(raw.trimmed());
  *tone = lowered.contains(QStringLiteral("enforc")) ? QStringLiteral("normal")
                                                    : QStringLiteral("warning");
}

QVariantMap detail_row(const QString& label, const QString& value,
                       const QString& tone = QStringLiteral("default")) {
  QVariantMap row;
  row.insert(QStringLiteral("label"), label);
  row.insert(QStringLiteral("value"), value.isEmpty() ? QStringLiteral("—") : value);
  row.insert(QStringLiteral("tone"), value.isEmpty() ? QStringLiteral("muted") : tone);
  return row;
}

QString observation_states(const domain::DeviceGroup& group) {
  QStringList states;
  for (const domain::Device& observation : group.observations) {
    states << QStringLiteral("%1:%2").arg(text(domain::to_string(observation.transport)),
                                         text(domain::to_string(observation.state)));
  }
  return states.join(QStringLiteral(", "));
}

struct GroupIdentity {
  std::string model;
  std::string codename;
};

GroupIdentity raw_group_identity(const domain::DeviceGroup& group) {
  GroupIdentity identity;
  for (const domain::Device& observation : group.observations) {
    if (identity.model.empty()) {
      const auto found = observation.properties.find("model");
      if (found != observation.properties.end() && !found->second.empty()) {
        identity.model = found->second;
      }
    }
    if (identity.codename.empty()) {
      for (const char* key : {"device", "product"}) {
        const auto found = observation.properties.find(key);
        if (found != observation.properties.end() && !found->second.empty()) {
          identity.codename = found->second;
          break;
        }
      }
    }
  }
  return identity;
}

bool is_unknown_device_value(const QString& value) {
  return value.isEmpty() || value == QStringLiteral("—") ||
         value == QStringLiteral("读取中") || value == QStringLiteral("未知设备") ||
         value == QStringLiteral("未知") || value == QStringLiteral("未知（fastboot）");
}

std::chrono::milliseconds wait_env_ms(const char* name, long long fallback_ms,
                                      long long minimum_ms) {
  bool ok = false;
  const qlonglong value = qEnvironmentVariableIntValue(name, &ok);
  if (!ok || value < minimum_ms) {
    return std::chrono::milliseconds(fallback_ms);
  }
  return std::chrono::milliseconds(value);
}

services::DeviceWaitMode wait_mode_for_reboot_target(domain::RebootTarget target) {
  switch (target) {
    case domain::RebootTarget::System:
    case domain::RebootTarget::Recovery:
      return services::DeviceWaitMode::Adb;
    case domain::RebootTarget::Bootloader:
    case domain::RebootTarget::Fastbootd:
      return services::DeviceWaitMode::Fastboot;
    case domain::RebootTarget::Edl:
      break;
  }
  return services::DeviceWaitMode::Any;
}

std::string wait_mode_token(services::DeviceWaitMode mode) {
  switch (mode) {
    case services::DeviceWaitMode::Adb:
      return "adb";
    case services::DeviceWaitMode::Fastboot:
      return "fastboot";
    case services::DeviceWaitMode::Any:
      return "device";
  }
  return "device";
}

QString wait_mode_label(services::DeviceWaitMode mode) {
  switch (mode) {
    case services::DeviceWaitMode::Adb:
      return QStringLiteral("ADB");
    case services::DeviceWaitMode::Fastboot:
      return QStringLiteral("Fastboot");
    case services::DeviceWaitMode::Any:
      return QStringLiteral("设备");
  }
  return QStringLiteral("设备");
}

std::string duration_text(std::chrono::milliseconds duration) {
  if (duration.count() % 1000 == 0) {
    return std::to_string(duration.count() / 1000) + " 秒";
  }
  return std::to_string(duration.count()) + " 毫秒";
}

std::string wait_target_description(const std::string& target_label,
                                    services::DeviceWaitMode mode) {
  const std::string token = wait_mode_token(mode);
  if (target_label.empty() || target_label == token) {
    return token;
  }
  return target_label + "（" + token + "）";
}

core::Error mode_wait_cancelled_error(const std::string& serial,
                                      const std::string& target_label,
                                      services::DeviceWaitMode mode) {
  return core::Error{
      core::ErrorCode::Cancelled,
      "等待设备 '" + serial + "' 进入 " +
          wait_target_description(target_label, mode) + " 已取消",
      "设备就绪后重新执行该操作",
      {"serial: " + serial, "target: " + target_label,
       "mode: " + wait_mode_token(mode)}};
}

struct ActionModeWait {
  bool ok = false;
  services::ModeWaitResult result;
  core::Error error;
};

// Shared by every AI action: uses the same DeviceService::wait_for_mode as
// GUI recipe replay, updates the task capsule while waiting and honours the
// AI run's cancellation flag. Errors always name the serial and target mode.
ActionModeWait wait_for_action_mode(
    const std::string& serial, services::DeviceWaitMode mode,
    const std::string& target_label,
    const std::shared_ptr<std::atomic<bool>>& cancelled,
    const std::function<void(const QString&)>& set_title,
    const std::function<void(bool)>& set_cancellable,
    const domain::ToolPaths& tools, const platform::ProcessOptions& observe,
    bool auto_enter_fastboot, bool require_leave,
    const std::string& previous_state_token, const QString& restore_title) {
  ActionModeWait outcome;
  const auto timeout = wait_env_ms("LIUGUANG_AI_WAIT_TIMEOUT_MS", 90000, 100);
  const auto poll_interval = wait_env_ms("LIUGUANG_AI_WAIT_POLL_MS", 300, 100);
  const std::string target =
      target_label.empty() ? wait_mode_token(mode) : target_label;
  const std::string description = wait_target_description(target, mode);
  if (set_title) {
    set_title(QStringLiteral("等待设备进入 %1…").arg(wait_mode_label(mode)));
  }
  if (set_cancellable) {
    set_cancellable(true);
  }
  services::ModeWaitOptions options;
  options.wait.tools = tools;
  options.wait.process = observe;
  options.wait.timeout = timeout;
  options.wait.poll_interval = poll_interval;
  options.auto_enter_fastboot = auto_enter_fastboot;
  options.require_leave = require_leave;
  options.previous_state_token = previous_state_token;
  options.cancelled = [cancelled] { return cancelled && cancelled->load(); };
  services::DeviceService service;
  auto result = service.wait_for_mode(serial, mode, options);
  if (set_cancellable) {
    set_cancellable(false);
  }
  if (!result.ok()) {
    if (result.error().code == core::ErrorCode::Cancelled ||
        (cancelled && cancelled->load())) {
      outcome.error = mode_wait_cancelled_error(serial, target, mode);
    } else {
      core::Error error = result.error();
      error.message = "等待设备 '" + serial + "' 进入 " + description + " 失败：" +
                      result.error().message;
      error.context.push_back("serial: " + serial);
      error.context.push_back("target: " + target);
      error.context.push_back("mode: " + wait_mode_token(mode));
      outcome.error = std::move(error);
    }
    if (set_title && !restore_title.isEmpty()) {
      set_title(restore_title);
    }
    return outcome;
  }
  outcome.result = result.value();
  if (outcome.result.serial_changed) {
    outcome.error = core::Error{
        core::ErrorCode::WrongDeviceState,
        "等待设备 '" + serial + "' 进入 " + description + " 时检测到其他设备 '" +
            outcome.result.changed_serial + "'",
        "重新连接同一台设备后重试",
        {"serial: " + serial, "target: " + target,
         "mode: " + wait_mode_token(mode),
         "detected: " + outcome.result.changed_serial}};
  } else if (outcome.result.timed_out) {
    outcome.error = core::Error{
        core::ErrorCode::Timeout,
        "等待设备 '" + serial + "' 进入 " + description + " 超时（" +
            duration_text(timeout) + "）",
        "确认 USB 连接和设备状态后重试",
        {"serial: " + serial, "target: " + target,
         "mode: " + wait_mode_token(mode)}};
  } else if (!outcome.result.reached) {
    outcome.error = core::Error{
        core::ErrorCode::Timeout,
        "等待设备 '" + serial + "' 进入 " + description + " 超时",
        "确认 USB 连接和设备状态后重试",
        {"serial: " + serial, "target: " + target,
         "mode: " + wait_mode_token(mode)}};
  } else if (cancelled && cancelled->load()) {
    outcome.error = mode_wait_cancelled_error(serial, target, mode);
  } else {
    outcome.ok = true;
  }
  if (set_title && !restore_title.isEmpty()) {
    set_title(restore_title);
  }
  return outcome;
}

QString recipe_step_risk_note(const ft::ai::RecipeStep& step) {
  if (step.tool == "liuguang_flash") {
    return QStringLiteral(
        "高风险：刷入会覆盖目标分区，错误镜像可能导致设备无法启动或数据丢失；"
        "确认设备、分区、槽位与镜像内容");
  }
  if (step.tool == "liuguang_erase") {
    return QStringLiteral(
        "高风险：擦除会清空目标分区，通常无法恢复；错误分区可能导致设备无法启动");
  }
  if (step.tool == "liuguang_backup") {
    return QStringLiteral(
        "中风险：从设备读取分区内容会生成本地镜像文件，不会写入设备；"
        "请保持连接稳定并确保存储空间充足");
  }
  return QStringLiteral("中风险：重启会中断当前连接，并可能让未完成的操作失败；EDL 不受支持");
}

QVariantMap error_to_map(const QString& title, const core::Error& error) {
  QStringList context;
  for (const std::string& item : error.context) {
    context << text(item);
  }
  QVariantMap map;
  map.insert(QStringLiteral("title"), title);
  map.insert(QStringLiteral("code"), text(core::error_code_name(error.code)));
  map.insert(QStringLiteral("exitCode"), core::exit_code_value(error.code));
  map.insert(QStringLiteral("message"), text(error.message));
  map.insert(QStringLiteral("hint"), text(error.hint));
  map.insert(QStringLiteral("details"), context.join(QStringLiteral("\n")));
  map.insert(QStringLiteral("exitStatus"),
             error.exit_status.has_value() ? QString::number(*error.exit_status) : QString());
  return map;
}

struct DirectFlashOutcome {
  core::Result<void> result;
  std::string phase = "prepare";
  core::FileFingerprint initial;
  core::FileFingerprint final;
  bool drift = false;
};

struct DirectRestoreOutcome {
  core::Result<void> result;
  std::string phase = "prepare";
  services::VerifyResult verified;
};

struct ReplayStepReadyOutcome {
  bool cancelled = false;
  bool files_checked = false;
  bool files_ok = true;
  std::string files_error;
  ft::ai::RecipePlaybackCheck files;
  bool wait_ok = false;
  services::ModeWaitResult wait;
  core::Error wait_error;
};

struct AdbDashboardData {
  core::Result<domain::DeviceMetrics> metrics;
  core::Result<services::DeviceInfoResult> info;
};

struct LiveDeviceQueryResult {
  ft::ai::DeviceSnapshot snapshot;
  QString error;
};

bool same_device_records(const QVector<DeviceRecord>& left,
                         const QVector<DeviceRecord>& right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (int index = 0; index < left.size(); ++index) {
    const DeviceRecord& a = left.at(index);
    const DeviceRecord& b = right.at(index);
    if (a.serial != b.serial || a.model != b.model || a.codename != b.codename ||
        a.stateToken != b.stateToken || a.stateLabel != b.stateLabel ||
        a.tone != b.tone || a.fastboot != b.fastboot) {
      return false;
    }
  }
  return true;
}

std::string first_group_property(const domain::DeviceGroup& group, const char* key) {
  for (const domain::Device& observation : group.observations) {
    const auto found = observation.properties.find(key);
    if (found != observation.properties.end() && !found->second.empty()) {
      return found->second;
    }
  }
  return {};
}

std::string getvar_value(const std::vector<domain::GetvarEntry>& entries,
                         const std::initializer_list<const char*>& keys) {
  for (const char* key : keys) {
    for (const domain::GetvarEntry& entry : entries) {
      if (entry.key == key) {
        return entry.value;
      }
    }
  }
  return {};
}

QString live_unlocked_token(QString value) {
  value = value.trimmed();
  const QString lowered = value.toLower();
  if (lowered == QStringLiteral("yes") || lowered == QStringLiteral("true") ||
      lowered == QStringLiteral("1") || lowered == QStringLiteral("unlocked") ||
      lowered == QStringLiteral("已解锁")) {
    return QStringLiteral("unlocked");
  }
  if (lowered == QStringLiteral("no") || lowered == QStringLiteral("false") ||
      lowered == QStringLiteral("0") || lowered == QStringLiteral("locked") ||
      lowered == QStringLiteral("已锁定")) {
    return QStringLiteral("locked");
  }
  return value;
}

QString live_mode_for_state(domain::DeviceState state) {
  switch (state) {
    case domain::DeviceState::Fastboot:
      return QStringLiteral("fastboot");
    case domain::DeviceState::Fastbootd:
      return QStringLiteral("fastbootd");
    case domain::DeviceState::AdbDevice:
    case domain::DeviceState::Recovery:
    case domain::DeviceState::Sideload:
    case domain::DeviceState::Unauthorized:
    case domain::DeviceState::Offline:
    case domain::DeviceState::Authorizing:
      return QStringLiteral("adb");
    default:
      return text(domain::to_string(state));
  }
}

ft::ai::DeviceSnapshot query_live_ai_device_snapshot(
    const QString& preferred_serial, const QString& remembered_serial,
    const domain::ToolPaths& tools, const platform::ProcessOptions& observe,
    QString* error) {
  ft::ai::DeviceSnapshot snapshot;
  services::DeviceService service;
  const auto listed = service.list(tools, observe, true);
  if (!listed.ok()) {
    *error = QStringLiteral("实时读取设备列表失败：") + text(listed.error().message);
    return snapshot;
  }

  const std::vector<domain::DeviceGroup>& devices = listed.value().devices;
  const domain::DeviceGroup* selected = nullptr;
  const auto find = [&devices](const QString& serial) -> const domain::DeviceGroup* {
    if (serial.isEmpty()) {
      return nullptr;
    }
    for (const domain::DeviceGroup& group : devices) {
      if (text(group.serial) == serial) {
        return &group;
      }
    }
    return nullptr;
  };
  selected = find(preferred_serial);
  if (selected == nullptr) {
    selected = find(remembered_serial);
  }
  if (selected == nullptr && !devices.empty()) {
    selected = &devices.front();
  }
  if (selected == nullptr) {
    snapshot.connected = false;
    snapshot.state = bytes(QStringLiteral("未连接设备"));
    snapshot.captured_at =
        QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
    return snapshot;
  }

  snapshot.connected = true;
  snapshot.serial = selected->serial;
  snapshot.state = bytes(state_label(selected->state));
  snapshot.mode = bytes(live_mode_for_state(selected->state));
  snapshot.model = first_group_property(*selected, "model");
  snapshot.codename = first_group_property(*selected, "device");
  if (snapshot.codename.empty()) {
    snapshot.codename = first_group_property(*selected, "product");
  }

  if (selected->state == domain::DeviceState::AdbDevice) {
    services::DeviceInfoService info_service;
    const auto info = info_service.collect(selected->serial, tools, observe);
    if (info.ok()) {
      const domain::DeviceInfo& details = info.value().info;
      if (!details.model.empty()) {
        snapshot.model = details.model;
      }
      if (!details.codename.empty()) {
        snapshot.codename = details.codename;
      }
      snapshot.android_version = details.android_version;
      snapshot.build = details.build;
      snapshot.ab_slot = details.current_slot;
      if (details.unlocked.has_value()) {
        snapshot.unlocked = *details.unlocked ? "unlocked" : "locked";
      }
    }
  } else if (selected->state == domain::DeviceState::Fastboot ||
             selected->state == domain::DeviceState::Fastbootd) {
    const auto getvar = service.getvar(selected->serial, "all", tools, observe);
    if (getvar.ok()) {
      const std::vector<domain::GetvarEntry>& entries = getvar.value().entries;
      const std::string model = getvar_value(entries, {"model", "product"});
      if (!model.empty()) {
        snapshot.model = model;
      }
      const std::string codename = getvar_value(entries, {"product", "device"});
      if (!codename.empty()) {
        snapshot.codename = codename;
      }
      snapshot.android_version =
          getvar_value(entries, {"version-os", "android-version", "release-version"});
      snapshot.build = getvar_value(entries, {"build-version", "version-incremental",
                                               "build-number", "version-display"});
      snapshot.ab_slot = getvar_value(entries, {"current-slot"});
      const std::string unlocked = getvar_value(entries, {"unlocked", "device-unlocked"});
      if (!unlocked.empty()) {
        snapshot.unlocked = bytes(live_unlocked_token(text(unlocked)));
      }
    }
  }
  snapshot.captured_at =
      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  return snapshot;
}

}  // namespace

AppBackend::AppBackend(QObject* parent)
    : QObject(parent), devices_(new DeviceListModel(this)) {
  notifications_ = new NotificationCenter(this);
  toasts_ = new ToastCenter(this);
  connect(notifications_, &NotificationCenter::cancelRequested, this,
          [this] { cancelAiAction(); });
  resource_caption_ = QStringLiteral("ADB 设备");
  resource_hint_ = QStringLiteral(
      "选择已授权的 ADB 设备后，通过 adb shell 采集内部存储、运行内存、电池和 CPU 频率");
  storage_detail_ = QStringLiteral("—");
  memory_detail_ = QStringLiteral("—");
  battery_detail_ = QStringLiteral("—");
  remembered_serial_ =
      QSettings().value(QStringLiteral("device/lastSerial")).toString();

  ai_ = new AiController(this);
  ai_->setLogSink([this](const QString& line) { appendLog(line); });
  ai_->setDeviceSnapshotProvider([this] { return aiDeviceSnapshot(); });
  ai_->setLiveDeviceStateProvider(
      [this](AiController::LiveDeviceStateCompletion completion) {
        const QString preferred = selected_serial_;
        const QString remembered = remembered_serial_;
        const domain::ToolPaths tools = tools_;
        const platform::ProcessOptions observe = observationProcess();
        auto* watcher = new QFutureWatcher<LiveDeviceQueryResult>(this);
        connect(watcher, &QFutureWatcher<LiveDeviceQueryResult>::finished, this,
                [watcher, completion = std::move(completion)]() mutable {
                  LiveDeviceQueryResult result;
                  try {
                    result = watcher->result();
                  } catch (const std::exception& error) {
                    result.error =
                        QStringLiteral("读取设备状态失败：") +
                        QString::fromUtf8(error.what());
                  } catch (...) {
                    result.error = QStringLiteral("读取设备状态失败");
                  }
                  watcher->deleteLater();
                  completion(result.error.isEmpty(), std::move(result.snapshot),
                             result.error);
                });
        watcher->setFuture(QtConcurrent::run(
            [preferred, remembered, tools, observe] {
              QString error;
              LiveDeviceQueryResult result;
              result.snapshot = query_live_ai_device_snapshot(
                  preferred, remembered, tools, observe, &error);
              result.error = error;
              return result;
            }));
      });
  ai_->setRecentLogsProvider([this] { return log_lines_; });
  ai_->setOperationBlocker([this] { return recipeReplayBlocking(); });
  ai_->setActionCanceller([this] { cancelAiAction(); });
  ai_->setActionExecutor(
      [this](const QString& tool, const QJsonObject& arguments, const QJsonObject& context,
             AiController::ToolCompletion completion) {
        executeAiAction(tool, arguments, context, std::move(completion));
      });
  if (OfficialClient* client = ai_->officialClient()) {
    connect(client, &OfficialClient::shareOperationFinished, this,
            &AppBackend::handleShareOperationFinished);
    connect(client, &OfficialClient::stateChanged, this, [this] { emit cloudChanged(); });
  }
  reloadDeviceBook();
  reloadRecipes();
}

AppBackend::~AppBackend() { cancelAiAction(); }

QString AppBackend::version() const { return QString::fromUtf8(FT_VERSION); }

QString AppBackend::qtVersion() const { return QString::fromLatin1(qVersion()); }

int AppBackend::deviceCount() const { return devices_->count(); }

QString AppBackend::selectedModel() const {
  return selected_index_ >= 0 ? selected_model_ : QStringLiteral("—");
}

QString AppBackend::selectedCodename() const {
  return selected_index_ >= 0 ? selected_codename_ : QStringLiteral("—");
}

QString AppBackend::selectedStateLabel() const {
  return selected_index_ >= 0 ? selected_state_label_ : QStringLiteral("—");
}

QString AppBackend::selectedTone() const {
  return selected_index_ >= 0 && !selected_tone_.isEmpty() ? selected_tone_
                                                           : QStringLiteral("muted");
}

bool AppBackend::selectedIsFastboot() const {
  return selected_index_ >= 0 && selected_fastboot_;
}

QString AppBackend::connectionText() const {
  if (selected_index_ >= 0) {
    return QStringLiteral("已连接 · %1").arg(selected_state_label_);
  }
  if (deviceCount() > 0) {
    return QStringLiteral("请选择设备");
  }
  return QStringLiteral("未连接设备");
}

QString AppBackend::connectionTone() const {
  if (selected_index_ >= 0) {
    return selectedTone();
  }
  return deviceCount() > 0 ? QStringLiteral("warning") : QStringLiteral("muted");
}

platform::ProcessOptions AppBackend::observationProcess() const {
  platform::ProcessOptions options;
  options.timeout = std::chrono::seconds(10);
  return options;
}

services::OperationProcessOptions AppBackend::operationProcesses() const {
  services::OperationProcessOptions processes;
  processes.observe = observationProcess();
  // Writes and backup fetches must never be cut off by a short default timeout.
  processes.execute.timeout = std::chrono::milliseconds::zero();
  return processes;
}

std::optional<std::string> AppBackend::selectedSerialBytes() const {
  if (selected_serial_.isEmpty()) {
    return std::nullopt;
  }
  return bytes(selected_serial_);
}

QString AppBackend::valueFromGetvar(const std::initializer_list<const char*>& keys) const {
  if (selected_serial_.isEmpty() || getvar_serial_ != selected_serial_) {
    return {};
  }
  for (const char* key : keys) {
    for (const domain::GetvarEntry& entry : getvar_entries_) {
      if (entry.key == key) {
        return text(entry.value);
      }
    }
  }
  return {};
}

QString AppBackend::propertyFromSelected(const char* key) const {
  if (!selected_group_.has_value()) {
    return {};
  }
  for (const domain::Device& observation : selected_group_->observations) {
    const auto found = observation.properties.find(key);
    if (found != observation.properties.end()) {
      return text(found->second);
    }
  }
  return {};
}

void AppBackend::appendLog(const QString& text_value) {
  if (text_value.isEmpty()) {
    return;
  }
  const QStringList lines = text_value.split(QLatin1Char('\n'));
  for (const QString& line : lines) {
    log_lines_.append(line);
    if (echo_log_) {
      const QByteArray bytes_value = line.toUtf8();
      std::fwrite(bytes_value.constData(), 1, static_cast<std::size_t>(bytes_value.size()),
                  stderr);
      std::fputc('\n', stderr);
      std::fflush(stderr);
    }
  }
  while (log_lines_.size() > 1000) {
    log_lines_.removeFirst();
  }
  log_text_ = log_lines_.join(QLatin1Char('\n'));
  emit logChanged();
}

void AppBackend::appendErrorLog(const core::Error& error) {
  appendLog(QStringLiteral("Error [%1, exit %2]: %3")
                .arg(text(core::error_code_name(error.code)))
                .arg(core::exit_code_value(error.code))
                .arg(text(error.message)));
  if (!error.hint.empty()) {
    appendLog(QStringLiteral("Hint: %1").arg(text(error.hint)));
  }
  if (error.exit_status.has_value()) {
    appendLog(QStringLiteral("Tool exit status: %1").arg(*error.exit_status));
  }
  for (const std::string& item : error.context) {
    appendLog(text(item));
  }
}

void AppBackend::emitFailure(const QString& title, const core::Error& error,
                             bool offer_diagnostics) {
  appendErrorLog(error);
  if (notifications_->hasActiveTask()) {
    QString detail = text(error.message);
    if (!error.hint.empty()) {
      detail += QStringLiteral("\n") + text(error.hint);
    }
    notifications_->fail(QString(), title, detail);
  } else {
    emit errorOccurred(error_to_map(title, error));
  }
  if (offer_diagnostics) {
    QString command;
    for (const std::string& item : error.context) {
      if (!command.isEmpty()) {
        command += QLatin1Char('\n');
      }
      command += text(item);
    }
    emit diagnosticsSuggested(QStringLiteral("operation_failure"), title, command,
                              text(error.message),
                              title + QStringLiteral("：") + text(error.message));
  }
}

void AppBackend::emitUsageFailure(const QString& title, const QString& message,
                                  const QString& hint) {
  emitFailure(title, core::Error{core::ErrorCode::Usage, bytes(message), bytes(hint)});
}

void AppBackend::setBusy(bool busy, const QString& text_value) {
  const bool was_busy = busy_;
  const bool changed = busy_ != busy || busy_text_ != text_value;
  busy_ = busy;
  busy_text_ = busy ? text_value : QString();
  if (busy && !was_busy) {
    // Invalidate an in-flight device poll started before this operation so
    // its stale list cannot overwrite state during/after a write.
    ++device_poll_epoch_;
  }
  if (changed) {
    emit busyChanged();
  }
  updateDevicePolling();
}

int AppBackend::devicePollIntervalMs() const {
  const DevicePollDecision decision =
      device_poll_policy(window_active_, window_visible_, busy_,
                         recipeReplayBlocking() || !started_ || demo_);
  return decision.paused ? 0 : decision.interval_ms;
}

bool AppBackend::devicePollPaused() const { return devicePollIntervalMs() == 0; }

void AppBackend::setWindowActivity(bool active, bool visible) {
  if (window_active_ == active && window_visible_ == visible) {
    return;
  }
  const bool became_visible = visible && !window_visible_;
  window_active_ = active;
  window_visible_ = visible;
  updateDevicePolling(became_visible);
  emit devicePollChanged();
}

void AppBackend::updateDevicePolling(bool immediate) {
  if (device_poll_timer_ == nullptr) {
    return;
  }
  const DevicePollDecision decision =
      device_poll_policy(window_active_, window_visible_, busy_,
                         recipeReplayBlocking() || !started_ || demo_);
  if (decision.paused || device_poll_in_flight_) {
    if (device_poll_timer_->isActive()) {
      device_poll_timer_->stop();
    }
    return;
  }
  // The timer is single-shot: a completed poll (or a busy transition) always
  // reschedules it with the current adaptive interval.
  device_poll_timer_->start(immediate ? 0 : decision.interval_ms);
}

void AppBackend::finishInitialLoad() {
  if (initial_load_finished_) {
    return;
  }
  initial_load_finished_ = true;
  emit initialLoadChanged();
  emit initialLoadCompleted();
}

void AppBackend::finishSmoke() {
  if (smoke_finished_) {
    return;
  }
  smoke_finished_ = true;
  emit smokeFinished();
}

void AppBackend::appendCompletionLog(const QString& title, const QString& message,
                                     const QString& tone) {
  appendLog(QStringLiteral("%1: %2").arg(title, message));
  notifications_->complete(title, message, tone);
}

void AppBackend::toastWarning(const QString& title, const QString& message) {
  if (toasts_ != nullptr) {
    toasts_->warn(title, message);
  }
}

void AppBackend::setDetailsPending(bool pending) {
  if (details_pending_ == pending) {
    return;
  }
  details_pending_ = pending;
  rebuildDetails();
  emit selectionChanged();
}

void AppBackend::scheduleDetailsRefresh() {
  if (demo_) {
    return;
  }
  QTimer::singleShot(0, this, [this] {
    if (demo_ || busy_) {
      return;
    }
    if (selectedIsFastboot()) {
      fetchGetvar(QStringLiteral("all"), false, false, true);
    } else if (selected_adb_) {
      fetchAdbData(false, true);
    } else {
      updateMetricsForSelectionState();
    }
  });
}

void AppBackend::runDemoAsync(const QString& message, int delay_ms,
                              std::function<void()> done) {
  if (busy_) {
    return;
  }
  const QString task_id = beginTaskNotification(message);
  setBusy(true, message);
  QTimer::singleShot(delay_ms, this, [this, done = std::move(done), task_id]() {
    setBusy(false, {});
    done();
    hideTaskNotificationIfRunning(task_id);
  });
}

QString AppBackend::beginTaskNotification(const QString& message) {
  if (recipe_replay_active_ && recipe_replay_recipe_.has_value()) {
    notifications_->start(QStringLiteral("recipe-replay"),
                          recipeReplayNotificationTitle(),
                          recipeReplayNotificationDetail(message),
                          recipeReplayNotificationProgress());
    return QStringLiteral("recipe-replay");
  }
  const QString id = QStringLiteral("task-%1").arg(++notification_sequence_);
  notifications_->start(id, message);
  return id;
}

void AppBackend::hideTaskNotificationIfRunning(const QString& task_id) {
  if (recipe_replay_active_ && task_id == QStringLiteral("recipe-replay")) {
    return;
  }
  notifications_->hideIfRunning(task_id);
}

QString AppBackend::recipeReplayNotificationTitle() const {
  if (recipe_replay_recipe_.has_value() && !recipe_replay_recipe_->name.empty()) {
    return QStringLiteral("配方回放：") + text(recipe_replay_recipe_->name);
  }
  return QStringLiteral("配方回放");
}

double AppBackend::recipeReplayNotificationProgress() const {
  if (!recipe_replay_recipe_.has_value() || recipe_replay_recipe_->steps.empty()) {
    return -1.0;
  }
  return static_cast<double>(recipe_replay_index_) /
         static_cast<double>(recipe_replay_recipe_->steps.size());
}

QString AppBackend::recipeReplayNotificationDetail(const QString& detail) const {
  if (!recipe_replay_recipe_.has_value() || recipe_replay_recipe_->steps.empty() ||
      detail.isEmpty()) {
    return detail;
  }
  const int total = static_cast<int>(recipe_replay_recipe_->steps.size());
  const int current = std::min(std::max(recipe_replay_index_ + 1, 1), total);
  return QStringLiteral("第 %1/%2 步：%3").arg(current).arg(total).arg(detail);
}

void AppBackend::start(const QString& adb_path, const QString& fastboot_path, bool demo,
                       bool smoke) {
  if (started_) {
    return;
  }
  started_ = true;
  demo_ = demo;
  smoke_ = smoke;
  echo_log_ = smoke;
  tools_.adb = bytes(adb_path.trimmed());
  tools_.fastboot = bytes(fastboot_path.trimmed());
  emit demoChanged();
  appendLog(QStringLiteral("adb: %1").arg(adb_path));
  appendLog(QStringLiteral("fastboot: %1").arg(fastboot_path));
  if (demo_) {
    appendLog(QStringLiteral("Mode: QML shell demo data (no services are called)"));
    rebuildDemoResources();
    adoptDemoDevices();
    QTimer::singleShot(0, this, [this] { finishInitialLoad(); });
    return;
  }
  appendLog(QStringLiteral("Mode: ft_core services"));
  refreshDevices();
  if (device_poll_timer_ == nullptr) {
    device_poll_timer_ = new QTimer(this);
    device_poll_timer_->setSingleShot(true);
    connect(device_poll_timer_, &QTimer::timeout, this, [this] { pollDevices(); });
  }
  updateDevicePolling();
}

DeviceRecord AppBackend::recordForGroup(const domain::DeviceGroup& group) {
  DeviceRecord record;
  record.serial = text(group.serial);
  record.stateToken = text(domain::to_string(group.state));
  record.stateLabel = state_label(group.state);
  record.tone = state_tone(group.state);
  record.fastboot = group.state == domain::DeviceState::Fastboot ||
                    group.state == domain::DeviceState::Fastbootd;

  const GroupIdentity observed = raw_group_identity(group);
  if (!observed.model.empty() || !observed.codename.empty()) {
    snapshot_tracker_.remember_identity(group.serial, observed.model, observed.codename);
  }
  const ConfirmedIdentity cached = snapshot_tracker_.identity_for(group.serial);
  const QString model = text(observed.model.empty() ? cached.model : observed.model);
  const QString codename =
      text(observed.codename.empty() ? cached.codename : observed.codename);
  record.model = model.isEmpty() ? QStringLiteral("未知设备") : model;
  record.codename = device_codename_display(codename, record.fastboot);
  return record;
}

void AppBackend::adoptLiveDevices(std::vector<domain::DeviceGroup> groups,
                                  const std::vector<std::string>& warnings, bool log_summary) {
  const QString previous_serial = selected_serial_;
  groups_ = std::move(groups);
  QVector<DeviceRecord> records;
  records.reserve(static_cast<qsizetype>(groups_.size()));
  for (const domain::DeviceGroup& group : groups_) {
    records.push_back(recordForGroup(group));
  }
  devices_->setRecords(std::move(records));

  int desired = -1;
  for (int index = 0; index < static_cast<int>(groups_.size()); ++index) {
    if (text(groups_[static_cast<std::size_t>(index)].serial) == previous_serial) {
      desired = index;
      break;
    }
  }
  if (desired < 0 && !remembered_serial_.isEmpty()) {
    for (int index = 0; index < static_cast<int>(groups_.size()); ++index) {
      if (text(groups_[static_cast<std::size_t>(index)].serial) == remembered_serial_) {
        desired = index;
        break;
      }
    }
  }
  if (desired < 0 && !groups_.empty()) {
    desired = 0;
  }
  selectIndex(desired, false);

  if (log_summary) {
    appendLog(QStringLiteral("Devices: %1").arg(deviceCount()));
    if (groups_.empty()) {
      appendLog(QStringLiteral("No devices detected."));
    }
    for (const std::string& warning : warnings) {
      appendLog(QStringLiteral("Warning: %1").arg(text(warning)));
    }
    if (smoke_) {
      for (const DeviceRecord& record : devices_->records()) {
        appendLog(QStringLiteral("Smoke device: %1 codename=%2")
                      .arg(record.serial, record.codename));
      }
    }
  }
  emit devicesChanged();
}

void AppBackend::adoptDemoDevices() {
  if (demo_devices_.empty()) {
    DemoDevice xiomi;
    xiomi.serial = QStringLiteral("84af18d");
    xiomi.model = QStringLiteral("Xiaomi Pad 7 Pro");
    xiomi.codename = QStringLiteral("muya");
    xiomi.state_token = QStringLiteral("fastboot");
    xiomi.state_label = QStringLiteral("Fastboot");
    xiomi.tone = QStringLiteral("normal");
    xiomi.fastboot = true;
    xiomi.left_details = {
        detail_row(QStringLiteral("品牌"), QStringLiteral("Xiaomi")),
        detail_row(QStringLiteral("安卓版本"), QStringLiteral("16")),
        detail_row(QStringLiteral("CPU 型号"), QStringLiteral("SM8650")),
        detail_row(QStringLiteral("CPU 架构"), QStringLiteral("arm64-v8a")),
        detail_row(QStringLiteral("分辨率"), QStringLiteral("2136 × 3200")),
        detail_row(QStringLiteral("解锁状态"), QStringLiteral("已解锁"),
                   QStringLiteral("warning")),
        detail_row(QStringLiteral("A/B 分区"), QStringLiteral("支持 · 当前槽 a"),
                   QStringLiteral("normal")),
        detail_row(QStringLiteral("内核版本"),
                   QStringLiteral("6.1.138-android14-11-g7b8e94e37cfa")),
    };
    xiomi.right_details = {
        detail_row(QStringLiteral("型号"), QStringLiteral("Xiaomi Pad 7 Pro")),
        detail_row(QStringLiteral("设备代号"), QStringLiteral("muya")),
        detail_row(QStringLiteral("序列号"), QStringLiteral("84af18d")),
        detail_row(QStringLiteral("当前槽位"), QStringLiteral("a"), QStringLiteral("normal")),
        detail_row(QStringLiteral("系统构建"), QStringLiteral("OS3.0.302.0.WOYCNXM")),
        detail_row(QStringLiteral("构建日期"), QStringLiteral("2026-05-16 05:20:15")),
        detail_row(QStringLiteral("安全状态"), QStringLiteral("SELinux 严格模式"),
                   QStringLiteral("normal")),
        detail_row(QStringLiteral("Bootloader"), QStringLiteral("unlocked"),
                   QStringLiteral("warning")),
    };

    DemoDevice redmi;
    redmi.serial = QStringLiteral("ff4a1341");
    redmi.model = QStringLiteral("Redmi K40");
    redmi.codename = QStringLiteral("alioth");
    redmi.state_token = QStringLiteral("device");
    redmi.state_label = QStringLiteral("ADB 设备");
    redmi.tone = QStringLiteral("normal");
    redmi.fastboot = false;
    redmi.left_details = {
        detail_row(QStringLiteral("品牌"), QStringLiteral("Redmi")),
        detail_row(QStringLiteral("安卓版本"), QStringLiteral("13")),
        detail_row(QStringLiteral("CPU 型号"), QStringLiteral("Snapdragon 870")),
        detail_row(QStringLiteral("CPU 架构"), QStringLiteral("arm64-v8a")),
        detail_row(QStringLiteral("分辨率"), QStringLiteral("1080 × 2400")),
        detail_row(QStringLiteral("解锁状态"), QStringLiteral("已解锁"),
                   QStringLiteral("warning")),
        detail_row(QStringLiteral("A/B 分区"), QStringLiteral("支持 · 当前槽 b"),
                   QStringLiteral("normal")),
        detail_row(QStringLiteral("内核版本"),
                   QStringLiteral("4.19.157-perf-g2f3c5d1")),
    };
    redmi.right_details = {
        detail_row(QStringLiteral("型号"), QStringLiteral("Redmi K40")),
        detail_row(QStringLiteral("设备代号"), QStringLiteral("alioth")),
        detail_row(QStringLiteral("序列号"), QStringLiteral("ff4a1341")),
        detail_row(QStringLiteral("当前槽位"), QStringLiteral("b"), QStringLiteral("normal")),
        detail_row(QStringLiteral("系统构建"), QStringLiteral("OS1.0.10.0.TKHCNXM")),
        detail_row(QStringLiteral("构建日期"), QStringLiteral("2024-09-18 14:08:00")),
        detail_row(QStringLiteral("安全状态"), QStringLiteral("SELinux 严格模式"),
                   QStringLiteral("normal")),
        detail_row(QStringLiteral("Bootloader"), QStringLiteral("unlocked"),
                   QStringLiteral("warning")),
    };
    demo_devices_ = {xiomi, redmi};
  }

  const QString previous_serial = selected_serial_;
  QVector<DeviceRecord> records;
  records.reserve(static_cast<qsizetype>(demo_devices_.size()));
  for (const DemoDevice& device : demo_devices_) {
    DeviceRecord record;
    record.serial = device.serial;
    record.model = device.model;
    record.codename = device.codename;
    record.stateToken = device.state_token;
    record.stateLabel = device.state_label;
    record.tone = device.tone;
    record.fastboot = device.fastboot;
    records.push_back(std::move(record));
  }
  devices_->setRecords(std::move(records));

  int desired = -1;
  for (int index = 0; index < static_cast<int>(demo_devices_.size()); ++index) {
    if (demo_devices_[static_cast<std::size_t>(index)].serial == previous_serial) {
      desired = index;
      break;
    }
  }
  if (desired < 0) {
    desired = demo_devices_.empty() ? -1 : 0;
  }
  selectIndex(desired, false);
  appendLog(QStringLiteral("Devices: %1").arg(deviceCount()));
  emit devicesChanged();
}

void AppBackend::selectIndex(int index, bool allow_auto_details) {
  if (index < 0 || index >= devices_->count()) {
    index = -1;
  }
  const QString previous_serial = selected_serial_;
  const bool previous_adb = selected_adb_;
  const QVector<DeviceRecord>& records = devices_->records();
  selected_index_ = index;
  selected_group_.reset();

  if (index >= 0) {
    const DeviceRecord& record = records.at(index);
    selected_serial_ = record.serial;
    selected_model_ = record.model;
    selected_codename_ = record.codename;
    selected_state_label_ = record.stateLabel;
    selected_tone_ = record.tone;
    selected_fastboot_ = record.fastboot;
    selected_adb_ = record.stateToken == QStringLiteral("device");
    if (demo_) {
      const DemoDevice& device = demo_devices_[static_cast<std::size_t>(index)];
      left_details_ = device.left_details;
      right_details_ = device.right_details;
      details_pending_ = false;
    } else if (static_cast<std::size_t>(index) < groups_.size()) {
      selected_group_ = groups_[static_cast<std::size_t>(index)];
      const GroupIdentity observed = raw_group_identity(*selected_group_);
      DeviceObservation observation;
      observation.serial = selected_group_->serial;
      observation.state_token = record.stateToken.toStdString();
      observation.model = observed.model;
      observation.codename = observed.codename;
      const SnapshotTransition transition = snapshot_tracker_.observe(observation);
      if (transition.details_invalidated || transition.mode_changed) {
        // Mode-specific fields from the previous mode (ADB fingerprint, build,
        // slot, fastboot variables...) are dropped immediately. Only serial and
        // confirmed model/codename survive until the new mode is queried.
        ++mode_generation_;
        getvar_entries_.clear();
        getvar_serial_.clear();
        adb_info_.reset();
        adb_info_serial_.clear();
        details_pending_ = selected_adb_ || selected_fastboot_;
      }
      const ConfirmedIdentity identity =
          snapshot_tracker_.identity_for(selected_serial_.toStdString());
      if (!identity.model.empty()) {
        selected_model_ = text(identity.model);
      } else if (details_pending_) {
        selected_model_ = QStringLiteral("读取中");
      }
      if (!identity.codename.empty()) {
        selected_codename_ = text(identity.codename);
      } else if (details_pending_) {
        selected_codename_ = QStringLiteral("读取中");
      }
    }
  } else {
    selected_serial_.clear();
    selected_model_.clear();
    selected_codename_.clear();
    selected_state_label_.clear();
    selected_tone_.clear();
    selected_fastboot_ = false;
    selected_adb_ = false;
    left_details_.clear();
    right_details_.clear();
    if (!demo_) {
      ++mode_generation_;
      static_cast<void>(snapshot_tracker_.observe(DeviceObservation{}));
      getvar_entries_.clear();
      getvar_serial_.clear();
      adb_info_.reset();
      adb_info_serial_.clear();
      details_pending_ = false;
    }
  }
  if (!demo_) {
    rebuildDetails();
  } else {
    emit detailsChanged();
  }
  if (!demo_) {
    const bool same_adb_device =
        selected_adb_ && previous_adb && selected_serial_ == previous_serial;
    if (!same_adb_device) {
      updateMetricsForSelectionState();
    }
  }
  emit selectionChanged();

  if (!demo_ && allow_auto_details && !busy_) {
    if (selected_fastboot_) {
      fetchGetvar(QStringLiteral("all"), false, false);
    } else if (selected_adb_) {
      fetchAdbData(false);
    }
  }
}

void AppBackend::rebuildDetails() {
  if (selected_index_ < 0) {
    left_details_.clear();
    right_details_.clear();
    emit detailsChanged();
    return;
  }

  if (details_pending_ && !demo_) {
    // The previous mode's details were invalidated. Keep the serial and the
    // confirmed model/codename cache; every other field waits for the new
    // mode's query instead of showing stale ADB/fastboot values.
    const auto pending = [](const QString& label) {
      return detail_row(label, QStringLiteral("读取中"), QStringLiteral("muted"));
    };
    const QString model = is_unknown_device_value(selected_model_)
                              ? QStringLiteral("读取中")
                              : selected_model_;
    const QString codename = is_unknown_device_value(selected_codename_)
                                 ? QStringLiteral("读取中")
                                 : selected_codename_;
    const QString model_tone = model == QStringLiteral("读取中")
                                   ? QStringLiteral("muted")
                                   : QStringLiteral("default");
    const QString codename_tone = codename == QStringLiteral("读取中")
                                      ? QStringLiteral("muted")
                                      : QStringLiteral("default");
    left_details_ = {
        pending(QStringLiteral("品牌")),
        pending(QStringLiteral("安卓版本")),
        pending(QStringLiteral("CPU 型号")),
        pending(QStringLiteral("CPU 架构")),
        pending(QStringLiteral("分辨率")),
        pending(QStringLiteral("解锁状态")),
        pending(QStringLiteral("A/B 分区")),
        pending(QStringLiteral("内核版本")),
    };
    right_details_ = {
        detail_row(QStringLiteral("型号"), model, model_tone),
        detail_row(QStringLiteral("设备代号"), codename, codename_tone),
        detail_row(QStringLiteral("序列号"), selected_serial_),
        pending(QStringLiteral("当前槽位")),
        pending(QStringLiteral("系统构建")),
        pending(QStringLiteral("构建日期")),
        pending(QStringLiteral("安全状态")),
        pending(QStringLiteral("Bootloader")),
    };
    emit detailsChanged();
    return;
  }

  if (selected_adb_ && adb_info_.has_value() &&
      adb_info_serial_ == selected_serial_) {
    const domain::DeviceInfo& info = *adb_info_;
    const QString resolution =
        info.resolution.has_value()
            ? QStringLiteral("%1 × %2")
                  .arg(info.resolution->width)
                  .arg(info.resolution->height)
            : QString();
    QString unlocked;
    QString unlocked_tone = QStringLiteral("default");
    if (info.unlocked.has_value()) {
      unlocked = *info.unlocked ? QStringLiteral("已解锁") : QStringLiteral("已锁定");
      unlocked_tone = *info.unlocked ? QStringLiteral("warning")
                                     : QStringLiteral("normal");
    }
    const QString current_slot = text(info.current_slot);
    QString ab_value;
    QString ab_tone = QStringLiteral("normal");
    if (!current_slot.isEmpty()) {
      ab_value = QStringLiteral("支持 · 当前槽 %1").arg(current_slot);
    } else {
      ab_tone = QStringLiteral("muted");
    }
    QString model = !text(info.model).isEmpty() ? text(info.model)
                                                : propertyFromSelected("model");
    if (is_unknown_device_value(model) && !is_unknown_device_value(selected_model_)) {
      model = selected_model_;
    }
    QString codename = !text(info.codename).isEmpty() ? text(info.codename)
                                                      : propertyFromSelected("device");
    if (is_unknown_device_value(codename) && !is_unknown_device_value(selected_codename_)) {
      codename = selected_codename_;
    }
    const QString security_raw = text(info.selinux);
    QString security_value;
    QString security_tone = QStringLiteral("default");
    if (!security_raw.isEmpty()) {
      set_selinux_security(security_raw, &security_value, &security_tone);
    }
    const QString bootloader = text(info.bootloader);
    QString bootloader_tone = QStringLiteral("default");
    if (bootloader.compare(QStringLiteral("unlocked"), Qt::CaseInsensitive) == 0) {
      bootloader_tone = QStringLiteral("warning");
    } else if (bootloader.compare(QStringLiteral("locked"), Qt::CaseInsensitive) == 0) {
      bootloader_tone = QStringLiteral("normal");
    }

    left_details_ = {
        detail_row(QStringLiteral("品牌"), text(info.brand)),
        detail_row(QStringLiteral("安卓版本"), text(info.android_version)),
        detail_row(QStringLiteral("CPU 型号"), text(info.cpu_model)),
        detail_row(QStringLiteral("CPU 架构"), text(info.cpu_arch)),
        detail_row(QStringLiteral("分辨率"), resolution),
        detail_row(QStringLiteral("解锁状态"), unlocked, unlocked_tone),
        detail_row(QStringLiteral("A/B 分区"), ab_value, ab_tone),
        detail_row(QStringLiteral("内核版本"), text(info.kernel_version)),
    };
    right_details_ = {
        detail_row(QStringLiteral("型号"), model),
        detail_row(QStringLiteral("设备代号"), codename),
        detail_row(QStringLiteral("序列号"), selected_serial_),
        detail_row(QStringLiteral("当前槽位"), current_slot, QStringLiteral("normal")),
        detail_row(QStringLiteral("系统构建"), text(info.build)),
        detail_row(QStringLiteral("构建日期"), text(info.build_date)),
        detail_row(QStringLiteral("安全状态"), security_value, security_tone),
        detail_row(QStringLiteral("Bootloader"), bootloader, bootloader_tone),
    };
    emit detailsChanged();
    return;
  }

  if (!selected_group_.has_value()) {
    left_details_.clear();
    right_details_.clear();
    emit detailsChanged();
    return;
  }

  const QString brand = valueFromGetvar({"brand", "manufacturer"});
  const QString android_version =
      valueFromGetvar({"version-os", "android-version", "release-version"});
  const QString cpu_model = valueFromGetvar({"cpu-model", "soc-model", "chipset", "platform"});
  const QString cpu_arch = valueFromGetvar({"cpu-arch", "arch", "abi"});
  const QString resolution = valueFromGetvar({"resolution", "display-resolution"});
  const QString unlocked_raw = valueFromGetvar({"unlocked", "device-unlocked"});
  QString unlocked = unlocked_raw;
  QString unlocked_tone = QStringLiteral("default");
  if (unlocked_raw.isEmpty()) {
    unlocked.clear();
  } else if (truthy(unlocked_raw)) {
    unlocked = QStringLiteral("已解锁");
    unlocked_tone = QStringLiteral("warning");
  } else if (unlocked_raw.compare(QStringLiteral("no"), Qt::CaseInsensitive) == 0 ||
             unlocked_raw.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0 ||
             unlocked_raw == QStringLiteral("0")) {
    unlocked = QStringLiteral("已锁定");
    unlocked_tone = QStringLiteral("normal");
  }

  const QString slot_count = valueFromGetvar({"slot-count"});
  const QString current_slot = valueFromGetvar({"current-slot"});
  bool has_slot = false;
  for (const domain::GetvarEntry& entry : getvar_entries_) {
    if (entry.key.rfind("has-slot:", 0) == 0 && truthy(text(entry.value))) {
      has_slot = true;
      break;
    }
  }
  QString ab_value;
  QString ab_tone = QStringLiteral("normal");
  if (!current_slot.isEmpty()) {
    ab_value = QStringLiteral("支持 · 当前槽 %1").arg(current_slot);
  } else if (!slot_count.isEmpty()) {
    bool number_ok = false;
    const int slot_total = slot_count.toInt(&number_ok);
    if (number_ok && slot_total > 1) {
      ab_value = QStringLiteral("支持 · %1 槽").arg(slot_total);
    } else if (number_ok && slot_total == 1) {
      ab_value = QStringLiteral("单槽");
      ab_tone = QStringLiteral("muted");
    }
  } else if (has_slot) {
    ab_value = QStringLiteral("支持");
  }
  if (ab_value.isEmpty()) {
    ab_tone = QStringLiteral("muted");
  }

  const QString kernel = valueFromGetvar({"kernel-version", "kernel"});
  QString model = !propertyFromSelected("model").isEmpty()
                      ? propertyFromSelected("model")
                      : valueFromGetvar({"model", "product"});
  if (is_unknown_device_value(model) && !is_unknown_device_value(selected_model_)) {
    model = selected_model_;
  }
  QString codename = propertyFromSelected("device");
  if (codename.isEmpty()) {
    codename = propertyFromSelected("product");
  }
  if (codename.isEmpty()) {
    codename = valueFromGetvar({"product", "device"});
  }
  if (codename.isEmpty() && selected_fastboot_) {
    codename = device_codename_display({}, true);
  }
  if (is_unknown_device_value(codename)) {
    if (!is_unknown_device_value(selected_codename_)) {
      codename = selected_codename_;
    } else if (selected_fastboot_) {
      codename = device_codename_display({}, true);
    }
  }
  const QString build = valueFromGetvar(
      {"build-version", "version-incremental", "build-number", "version-display"});
  const QString build_date = valueFromGetvar({"build-date", "build-time"});
  const QString secure = valueFromGetvar({"secure", "selinux"});
  QString security_value;
  QString security_tone = QStringLiteral("default");
  if (!secure.isEmpty()) {
    if (truthy(secure)) {
      security_value = QStringLiteral("Secure Boot 已启用");
      security_tone = QStringLiteral("normal");
    } else if (secure.compare(QStringLiteral("no"), Qt::CaseInsensitive) == 0 ||
               secure.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0 ||
               secure == QStringLiteral("0")) {
      security_value = QStringLiteral("Secure Boot 未启用");
      security_tone = QStringLiteral("warning");
    } else {
      set_selinux_security(secure, &security_value, &security_tone);
    }
  }
  const QString bootloader = valueFromGetvar({"version-bootloader", "bootloader"});

  left_details_ = {
      detail_row(QStringLiteral("品牌"), brand),
      detail_row(QStringLiteral("安卓版本"), android_version),
      detail_row(QStringLiteral("CPU 型号"), cpu_model),
      detail_row(QStringLiteral("CPU 架构"), cpu_arch),
      detail_row(QStringLiteral("分辨率"), resolution),
      detail_row(QStringLiteral("解锁状态"), unlocked, unlocked_tone),
      detail_row(QStringLiteral("A/B 分区"), ab_value, ab_tone),
      detail_row(QStringLiteral("内核版本"), kernel),
  };
  right_details_ = {
      detail_row(QStringLiteral("型号"), model),
      detail_row(QStringLiteral("设备代号"), codename),
      detail_row(QStringLiteral("序列号"), selected_serial_),
      detail_row(QStringLiteral("当前槽位"), current_slot, QStringLiteral("normal")),
      detail_row(QStringLiteral("系统构建"), build),
      detail_row(QStringLiteral("构建日期"), build_date),
      detail_row(QStringLiteral("安全状态"), security_value, security_tone),
      detail_row(QStringLiteral("Bootloader"), bootloader),
  };
  emit detailsChanged();
}

void AppBackend::rebuildDemoResources() {
  storage_available_ = true;
  memory_available_ = true;
  battery_available_ = true;
  cpu_available_ = true;
  storage_percent_ = 66;
  storage_detail_ = QStringLiteral("125.64 / 256 GB");
  memory_percent_ = 68;
  memory_detail_ = QStringLiteral("7.87 / 11.64 GB");
  battery_percent_ = 100;
  battery_detail_ = QStringLiteral("33.9 °C");
  resource_caption_ = QStringLiteral("示例数据");
  resource_hint_ = QString();
  cpu_frequencies_.clear();
  const int frequencies[] = {595, 2016, 2016, 2011, 633, 633, 633, 633};
  for (int index = 0; index < 8; ++index) {
    QVariantMap core;
    core.insert(QStringLiteral("core"), QStringLiteral("C%1").arg(index));
    core.insert(QStringLiteral("mhz"), frequencies[index]);
    core.insert(QStringLiteral("text"), QStringLiteral("%1 MHz").arg(frequencies[index]));
    core.insert(QStringLiteral("percent"),
                static_cast<int>(frequencies[index] * 100 / 2016));
    cpu_frequencies_.append(core);
  }
  emit resourcesChanged();
}

void AppBackend::setMetricsUnavailable(const QString& caption, const QString& hint,
                                       const QString& detail) {
  storage_available_ = false;
  memory_available_ = false;
  battery_available_ = false;
  cpu_available_ = false;
  storage_percent_ = 0;
  memory_percent_ = 0;
  battery_percent_ = 0;
  storage_detail_ = detail;
  memory_detail_ = detail;
  battery_detail_ = detail;
  cpu_frequencies_.clear();
  resource_caption_ = caption;
  resource_hint_ = hint;
  emit resourcesChanged();
}

void AppBackend::setMetricsPending() {
  setMetricsUnavailable(
      QStringLiteral("ADB 设备"),
      QStringLiteral("正在通过 adb shell 采集内部存储、运行内存、电池和 CPU 频率"),
      QStringLiteral("—"));
}

void AppBackend::updateMetricsForSelectionState() {
  if (demo_) {
    return;
  }
  if (selected_index_ >= 0 && selected_adb_) {
    setMetricsPending();
    return;
  }
  if (selected_index_ < 0) {
    bool has_adb_device = false;
    const QVector<DeviceRecord>& records = devices_->records();
    for (const DeviceRecord& record : records) {
      if (record.stateToken == QStringLiteral("device")) {
        has_adb_device = true;
        break;
      }
    }
    if (deviceCount() == 0) {
      setMetricsUnavailable(
          QStringLiteral("需 ADB 设备"),
          QStringLiteral("连接 Android 设备并开启 USB 调试后刷新，资源通过 adb shell 采集"),
          QStringLiteral("未连接"));
    } else if (has_adb_device) {
      setMetricsUnavailable(
          QStringLiteral("选择 ADB 设备"),
          QStringLiteral("在右下角选择一台已授权的 ADB 设备后，通过 adb shell 采集内部存储、"
                         "运行内存、电池和 CPU 频率"),
          QStringLiteral("待选择"));
    } else {
      setMetricsUnavailable(
          QStringLiteral("需 ADB 设备"),
          QStringLiteral("当前没有处于 Android ADB（device）状态的设备，资源通过 adb shell "
                         "采集，可切换到系统后刷新"),
          QStringLiteral("需 ADB 设备"));
    }
    return;
  }

  setMetricsUnavailable(
      QStringLiteral("需 ADB 设备"),
      QStringLiteral("资源通过 adb shell 采集，当前设备未处于 Android ADB（device）状态"
                     "切换到系统并授权 USB 调试后刷新即可"),
      QStringLiteral("需 ADB 设备"));
}

void AppBackend::applyMetrics(const domain::DeviceMetrics& metrics) {
  storage_available_ = true;
  storage_percent_ = metrics.storage.used_percent;
  storage_detail_ = QStringLiteral("%1 / %2 GB")
                        .arg(format_gb(metrics.storage.used_bytes),
                             format_gb(metrics.storage.total_bytes));
  memory_available_ = true;
  memory_percent_ = metrics.memory.used_percent;
  memory_detail_ = QStringLiteral("%1 / %2 GB")
                       .arg(format_gb(metrics.memory.used_bytes),
                            format_gb(metrics.memory.total_bytes));
  battery_available_ = true;
  battery_percent_ = metrics.battery.percent;
  battery_detail_ = metrics.battery.temperature_c.has_value()
                        ? QStringLiteral("%1 °C")
                              .arg(QString::number(*metrics.battery.temperature_c, 'f', 1))
                        : QStringLiteral("—");
  cpu_available_ = !metrics.cpu_frequencies.empty();
  cpu_frequencies_.clear();
  for (const domain::CpuFrequency& frequency : metrics.cpu_frequencies) {
    QVariantMap core;
    core.insert(QStringLiteral("core"), QStringLiteral("C%1").arg(frequency.core));
    core.insert(QStringLiteral("mhz"), frequency.current_mhz);
    core.insert(QStringLiteral("text"),
                QStringLiteral("%1 MHz").arg(frequency.current_mhz));
    core.insert(QStringLiteral("percent"), frequency.percent);
    cpu_frequencies_.append(core);
  }
  resource_caption_ = QStringLiteral("ADB 实时");
  resource_hint_ = QString();
  emit resourcesChanged();
}

void AppBackend::fetchAdbData(bool finish_initial_load, bool background) {
  if (demo_) {
    if (finish_initial_load) {
      finishInitialLoad();
    }
    return;
  }
  if (busy_) {
    if (finish_initial_load) {
      finishInitialLoad();
    }
    return;
  }
  if (!selected_adb_ || selected_serial_.isEmpty()) {
    updateMetricsForSelectionState();
    if (finish_initial_load) {
      finishInitialLoad();
    }
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  const QString requested_serial = selected_serial_;
  const std::uint64_t requested_generation = mode_generation_;
  runAsync<AdbDashboardData>(
      QStringLiteral("正在采集设备数据…"),
      [tools, observe, serial] {
        services::DeviceInfoService info_service;
        services::DeviceMetricsService metrics_service;
        return AdbDashboardData{metrics_service.collect(serial, tools, observe),
                                info_service.collect(serial, tools, observe)};
      },
      [this, finish_initial_load, requested_serial,
       requested_generation](AdbDashboardData data) {
        const bool current = requested_generation == mode_generation_ &&
                             selected_serial_ == requested_serial && selected_adb_;
        auto log_error = [this](const QString& title, const core::Error& error) {
          appendLog(QStringLiteral("Warning: %1：%2").arg(title, text(error.message)));
          if (!error.hint.empty()) {
            appendLog(QStringLiteral("Hint: %1").arg(text(error.hint)));
          }
          for (const std::string& item : error.context) {
            appendLog(text(item));
          }
        };

        if (data.info.ok()) {
          const services::DeviceInfoResult& info_result = data.info.value();
          for (const std::string& warning : info_result.warnings) {
            appendLog(QStringLiteral("Warning: 设备详情：%1").arg(text(warning)));
          }
          if (!info_result.info.codename.empty()) {
            services::shared_fastboot_codename_cache()->remember_adb(
                bytes(requested_serial), info_result.info.codename);
          }
          snapshot_tracker_.remember_identity(
              bytes(requested_serial), info_result.info.model,
              info_result.info.codename);
          const ConfirmedIdentity identity =
              snapshot_tracker_.identity_for(bytes(requested_serial));
          bool identity_changed = false;
          if (!identity.model.empty() && selected_model_ != text(identity.model)) {
            selected_model_ = text(identity.model);
            identity_changed = true;
          }
          if (!identity.codename.empty() &&
              selected_codename_ != text(identity.codename)) {
            selected_codename_ = text(identity.codename);
            identity_changed = true;
          }
          if (current) {
            adb_info_ = info_result.info;
            adb_info_serial_ = requested_serial;
            details_pending_ = false;
            snapshot_tracker_.mark_details_valid();
            rebuildDetails();
            if (identity_changed) {
              emit selectionChanged();
            }
          }
          appendLog(
              QStringLiteral("Collected device info from %1: brand=%2 model=%3 "
                             "android=%4 slot=%5")
                  .arg(requested_serial, text(info_result.info.brand),
                       text(info_result.info.model),
                       text(info_result.info.android_version),
                       text(info_result.info.current_slot)));
        } else {
          const core::Error& error = data.info.error();
          log_error(QStringLiteral("设备详情采集失败"), error);
          if (current) {
            adb_info_.reset();
            adb_info_serial_.clear();
            details_pending_ = false;
            rebuildDetails();
          }
        }

        if (data.metrics.ok()) {
          if (current) {
            applyMetrics(data.metrics.value());
            appendLog(QStringLiteral("Collected device metrics from %1: storage=%2% "
                                     "memory=%3% battery=%4% cpu=%5")
                          .arg(text(data.metrics.value().serial),
                               QString::number(data.metrics.value().storage.used_percent),
                               QString::number(data.metrics.value().memory.used_percent),
                               QString::number(data.metrics.value().battery.percent),
                               QString::number(static_cast<qulonglong>(
                                   data.metrics.value().cpu_frequencies.size()))));
          }
        } else {
          const core::Error& error = data.metrics.error();
          log_error(QStringLiteral("设备数据采集失败"), error);
          if (current) {
            if (error.code == core::ErrorCode::Unauthorized ||
                error.code == core::ErrorCode::WrongDeviceState ||
                error.code == core::ErrorCode::NoDevice ||
                error.code == core::ErrorCode::MultipleDevices ||
                error.code == core::ErrorCode::DeviceNotFound) {
              setMetricsUnavailable(
                  QStringLiteral("需 ADB 设备"),
                  QStringLiteral("设备数据采集需要 Android 系统下已授权的 ADB 设备（device "
                                 "状态）"),
                  QStringLiteral("需 ADB 设备"));
            } else {
              setMetricsUnavailable(
                  QStringLiteral("采集失败"),
                  QStringLiteral("设备数据采集失败，详见运行日志"),
                  QStringLiteral("不可用"));
            }
          }
        }
        if (finish_initial_load) {
          finishInitialLoad();
        }
      },
      [this, finish_initial_load, requested_serial,
       requested_generation] {
        const bool current = requested_generation == mode_generation_ &&
                             selected_serial_ == requested_serial && selected_adb_;
        if (current) {
          adb_info_.reset();
          adb_info_serial_.clear();
          details_pending_ = false;
          rebuildDetails();
          setMetricsUnavailable(QStringLiteral("采集失败"),
                                QStringLiteral("设备数据采集失败，详见运行日志"),
                                QStringLiteral("不可用"));
        }
        if (finish_initial_load) {
          finishInitialLoad();
        }
      },
      !background);
}

void AppBackend::selectDevice(const QString& serial) {
  if (busy_ || recipeReplayBlocking()) {
    return;
  }
  const QVector<DeviceRecord>& records = devices_->records();
  for (int index = 0; index < records.size(); ++index) {
    if (records.at(index).serial == serial) {
      remembered_serial_ = serial;
      if (!demo_) {
        QSettings().setValue(QStringLiteral("device/lastSerial"), serial);
      }
      selectIndex(index, true);
      return;
    }
  }
}

void AppBackend::refreshDevices() {
  if (busy_ || !started_) {
    return;
  }
  if (demo_) {
    runDemoAsync(QStringLiteral("正在刷新设备…"), 450, [this] {
      adoptDemoDevices();
      emit devicesChanged();
    });
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  runAsync<core::Result<services::DeviceList>>(
      QStringLiteral("正在刷新设备…"),
      [tools, observe] {
        services::DeviceService service;
        return service.list(tools, observe, true);
      },
      [this](core::Result<services::DeviceList> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("刷新设备失败"), result.error());
          finishInitialLoad();
          if (smoke_) {
            finishSmoke();
          }
          return;
        }
        adoptLiveDevices(result.value().devices, result.value().warnings, true);
        if (smoke_) {
          finishInitialLoad();
          startSmoke();
          return;
        }
        if (selectedIsFastboot()) {
          fetchGetvar(QStringLiteral("all"), false, true);
        } else if (selected_adb_) {
          fetchAdbData(true);
        } else {
          finishInitialLoad();
        }
      },
      [this] {
        finishInitialLoad();
        if (smoke_) {
          finishSmoke();
        }
      });
}

void AppBackend::pollDevices() {
  if (!started_ || demo_ || busy_ || device_poll_in_flight_ ||
      recipeReplayBlocking() || !window_visible_) {
    updateDevicePolling();
    return;
  }
  device_poll_in_flight_ = true;
  const std::uint64_t poll_epoch = device_poll_epoch_;
  const auto tools = tools_;
  const auto observe = observationProcess();
  auto* watcher =
      new QFutureWatcher<core::Result<services::DeviceList>>(this);
  connect(watcher, &QFutureWatcher<core::Result<services::DeviceList>>::finished,
          this, [this, watcher, poll_epoch] {
            device_poll_in_flight_ = false;
            std::optional<core::Result<services::DeviceList>> result_value;
            try {
              result_value.emplace(watcher->result());
            } catch (const std::exception& error) {
              appendLog(QStringLiteral("Warning: 实时设备检测失败：%1")
                            .arg(QString::fromUtf8(error.what())));
            } catch (...) {
              appendLog(QStringLiteral("Warning: 实时设备检测失败"));
            }
            watcher->deleteLater();
            if (!started_ || demo_ || busy_ || recipeReplayBlocking() ||
                !window_visible_ || poll_epoch != device_poll_epoch_) {
              updateDevicePolling();
              return;
            }
            if (!result_value.has_value()) {
              updateDevicePolling();
              return;
            }
            core::Result<services::DeviceList>& result = *result_value;
            if (!result.ok()) {
              const QString message = text(result.error().message);
              if (message != device_poll_last_error_) {
                appendLog(QStringLiteral("Warning: 实时设备检测失败：%1").arg(message));
                device_poll_last_error_ = message;
              }
              updateDevicePolling();
              return;
            }
            device_poll_last_error_.clear();
            QVector<DeviceRecord> records;
            for (const domain::DeviceGroup& group : result.value().devices) {
              records.push_back(recordForGroup(group));
            }
            if (same_device_records(devices_->records(), records)) {
              updateDevicePolling();
              return;
            }
            const QString previous_serial = selected_serial_;
            const QString previous_model = selected_model_;
            const QString previous_codename = selected_codename_;
            const bool previous_adb = selected_adb_;
            const bool previous_fastboot = selected_fastboot_;
            adoptLiveDevices(std::move(result.value().devices),
                             result.value().warnings, true);
            QStringList states;
            for (const DeviceRecord& record : devices_->records()) {
              states << QStringLiteral("%1 %2").arg(record.serial, record.stateLabel);
            }
            appendLog(QStringLiteral("实时设备更新：%1")
                          .arg(states.isEmpty() ? QStringLiteral("无设备")
                                                : states.join(QStringLiteral("，"))));
            // Refresh details only when the selected device (serial, mode,
            // state or observed identity) actually changed. A change to
            // another device in the list must not re-read the selected
            // device's getvar/ADB details.
            const bool selected_changed =
                previous_serial != selected_serial_ ||
                previous_model != selected_model_ ||
                previous_codename != selected_codename_ ||
                previous_adb != selected_adb_ ||
                previous_fastboot != selected_fastboot_ || details_pending_;
            if (selected_changed) {
              if (selectedIsFastboot()) {
                fetchGetvar(QStringLiteral("all"), false, false, true);
              } else if (selected_adb_) {
                fetchAdbData(false, true);
              } else {
                updateMetricsForSelectionState();
              }
            }
            updateDevicePolling();
          });
  watcher->setFuture(QtConcurrent::run([tools, observe] {
    services::DeviceService service;
    return service.list(tools, observe, true);
  }));
}

void AppBackend::appendGetvarLog(const services::GetvarResult& result) {
  appendLog(QStringLiteral("getvar %1 on %2:")
                .arg(text(result.variable), text(result.serial)));
  if (result.entries.empty()) {
    appendLog(QStringLiteral("  (no entries)"));
  }
  for (const domain::GetvarEntry& entry : result.entries) {
    appendLog(QStringLiteral("  %1: %2").arg(text(entry.key), text(entry.value)));
  }
  for (const std::string& warning : result.warnings) {
    appendLog(QStringLiteral("Warning: %1").arg(text(warning)));
  }
}

void AppBackend::appendWaitLog(const services::WaitResult& result) {
  const QString target = text(domain::to_string(result.target));
  if (result.reached) {
    appendLog(QStringLiteral("Device '%1' reached '%2' after %3 poll(s).")
                  .arg(text(result.serial), target, QString::number(result.polls)));
  } else {
    QString line = QStringLiteral("Timed out waiting for '%1' to reach '%2' after %3 poll(s).")
                       .arg(text(result.serial), target, QString::number(result.polls));
    if (result.target_device.has_value()) {
      line += QStringLiteral(" Last observation: %1.")
                  .arg(observation_states(*result.target_device));
    }
    appendLog(line);
  }
  for (const std::string& warning : result.warnings) {
    appendLog(QStringLiteral("Warning: %1").arg(text(warning)));
  }
}

void AppBackend::fetchGetvar(const QString& variable, bool manual, bool finish_initial_load,
                             bool background) {
  const QString normalized = variable.trimmed();
  if (normalized.isEmpty()) {
    emitUsageFailure(QStringLiteral("读取变量失败"), QStringLiteral("变量名不能为空"),
                     QStringLiteral("输入 all 或一个 fastboot 变量名"));
    if (finish_initial_load) {
      finishInitialLoad();
    }
    return;
  }

  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("读取变量失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      if (finish_initial_load) {
        finishInitialLoad();
      }
      return;
    }
    const QString serial = selected_serial_;
    const QString codename = selected_codename_;
    QString slot = QStringLiteral("a");
    for (const QVariant& row_value : left_details_) {
      const QVariantMap row = row_value.toMap();
      if (row.value(QStringLiteral("label")).toString() == QStringLiteral("A/B 分区")) {
        const QString value = row.value(QStringLiteral("value")).toString();
        const qsizetype marker = value.indexOf(QStringLiteral("槽 "));
        if (marker >= 0) {
          slot = value.mid(marker + 2).trimmed();
        }
      }
    }
    const QList<QPair<QString, QString>> entries = {
        {QStringLiteral("current-slot"), slot},
        {QStringLiteral("slot-count"), QStringLiteral("2")},
        {QStringLiteral("unlocked"), QStringLiteral("yes")},
        {QStringLiteral("product"), codename},
        {QStringLiteral("has-slot:boot"), QStringLiteral("yes")},
        {QStringLiteral("serialno"), serial},
    };
    runDemoAsync(QStringLiteral("正在读取 Fastboot 变量…"), 500,
                 [this, manual, finish_initial_load, normalized, serial, entries] {
                   if (manual) {
                     appendLog(QStringLiteral("getvar %1 on %2:").arg(normalized, serial));
                     int count = 0;
                     for (const auto& pair : entries) {
                       if (normalized != QStringLiteral("all") &&
                           pair.first != normalized) {
                         continue;
                       }
                       appendLog(QStringLiteral("  %1: %2").arg(pair.first, pair.second));
                       ++count;
                     }
                     if (count == 0) {
                       appendLog(QStringLiteral("  (no entries)"));
                     }
                     QString message;
                     if (normalized == QStringLiteral("all")) {
                       message = QStringLiteral("已读取 %1 项变量（演示数据）").arg(count);
                     } else {
                       message = QStringLiteral("演示模式：变量 %1 没有示例值").arg(normalized);
                       for (const auto& pair : entries) {
                         if (pair.first == normalized) {
                           message = QStringLiteral("%1: %2（演示数据）")
                                         .arg(normalized, pair.second);
                           break;
                         }
                       }
                     }
                     appendCompletionLog(QStringLiteral("Fastboot 变量"), message,
                                         QStringLiteral("success"));
                   }
                   if (finish_initial_load) {
                     finishInitialLoad();
                   }
                 });
    return;
  }

  if (busy_) {
    return;
  }
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  const QString requested_serial = selected_serial_;
  const std::uint64_t requested_generation = mode_generation_;
  const std::string variable_bytes = bytes(normalized);
  const QString message = manual ? QStringLiteral("正在读取 Fastboot 变量…")
                                 : QStringLiteral("正在读取设备详情…");
  runAsync<core::Result<services::GetvarResult>>(
      message,
      [tools, observe, serial, variable_bytes] {
        services::DeviceService service;
        return service.getvar(serial, variable_bytes, tools, observe);
      },
      [this, manual, normalized, finish_initial_load, requested_serial,
       requested_generation](core::Result<services::GetvarResult> result) {
        const bool current = requested_generation == mode_generation_ &&
                             selected_serial_ == requested_serial && selected_fastboot_;
        if (!result.ok()) {
          if (manual) {
            emitFailure(QStringLiteral("读取变量失败"), result.error());
          } else {
            appendLog(QStringLiteral("Warning: 自动读取设备详情失败：%1")
                          .arg(text(result.error().message)));
          }
          if (current && normalized == QStringLiteral("all") && details_pending_) {
            details_pending_ = false;
            rebuildDetails();
          }
          if (finish_initial_load) {
            finishInitialLoad();
          }
          return;
        }
        const services::GetvarResult& value = result.value();
        if (normalized == QStringLiteral("all") && current) {
          getvar_serial_ = text(value.serial);
          getvar_entries_ = value.entries;
          const std::string model = getvar_value(value.entries, {"model"});
          const std::string codename = getvar_value(value.entries, {"product", "device"});
          if (!model.empty() || !codename.empty()) {
            snapshot_tracker_.remember_identity(bytes(requested_serial), model, codename);
          }
          const ConfirmedIdentity identity =
              snapshot_tracker_.identity_for(bytes(requested_serial));
          bool identity_changed = false;
          if (!identity.model.empty() && selected_model_ != text(identity.model)) {
            selected_model_ = text(identity.model);
            identity_changed = true;
          }
          if (!identity.codename.empty() &&
              selected_codename_ != text(identity.codename)) {
            selected_codename_ = text(identity.codename);
            identity_changed = true;
          }
          details_pending_ = false;
          snapshot_tracker_.mark_details_valid();
          rebuildDetails();
          if (identity_changed) {
            emit selectionChanged();
          }
        }
        if (manual) {
          appendGetvarLog(value);
          if (normalized == QStringLiteral("all")) {
            appendCompletionLog(
                QStringLiteral("Fastboot 变量"),
                QStringLiteral("已读取 %1 项变量").arg(value.entries.size()),
                QStringLiteral("success"));
          } else {
            QStringList lines;
            for (const domain::GetvarEntry& entry : value.entries) {
              lines << QStringLiteral("%1: %2").arg(text(entry.key), text(entry.value));
            }
            if (lines.isEmpty()) {
              lines << QStringLiteral("（无条目）");
            }
            appendCompletionLog(QStringLiteral("Fastboot 变量"), lines.join(QLatin1Char('\n')),
                                QStringLiteral("success"));
          }
        } else {
          appendLog(QStringLiteral("Read %1 Fastboot variable(s) from %2.")
                        .arg(QString::number(value.entries.size()), text(value.serial)));
          for (const std::string& warning : value.warnings) {
            appendLog(QStringLiteral("Warning: %1").arg(text(warning)));
          }
        }
        if (finish_initial_load) {
          finishInitialLoad();
        }
      },
      [this, finish_initial_load, requested_serial, requested_generation] {
        const bool current = requested_generation == mode_generation_ &&
                             selected_serial_ == requested_serial && selected_fastboot_;
        if (current && details_pending_) {
          details_pending_ = false;
          rebuildDetails();
        }
        if (finish_initial_load) {
          finishInitialLoad();
        }
      },
      !background);
}

void AppBackend::readGetvar(const QString& variable) {
  if (busy_ || !started_) {
    return;
  }
  fetchGetvar(variable, true, false);
}

void AppBackend::waitForState(const QString& state, int timeout_seconds) {
  if (busy_ || !started_) {
    return;
  }
  const QString token = state.trimmed().toLower();
  const domain::DeviceState target = domain::device_state_from_token(bytes(token));
  if (target == domain::DeviceState::Unknown) {
    emitUsageFailure(QStringLiteral("等待参数无效"),
                     QStringLiteral("无法识别目标状态 '%1'").arg(state.trimmed()),
                     QStringLiteral("可用状态：device、fastboot、recovery、sideload、"
                                    "unauthorized、offline、authorizing、host"));
    return;
  }
  if (target == domain::DeviceState::Fastbootd) {
    emitUsageFailure(QStringLiteral("等待参数无效"),
                     QStringLiteral("暂不能通过 adb/fastboot devices 可靠观测 fastbootd"),
                     QStringLiteral("可改用 getvar is-userspace 手动确认"));
    return;
  }
  if (timeout_seconds < 0) {
    emitUsageFailure(QStringLiteral("等待参数无效"), QStringLiteral("超时时间不能为负数"),
                     QStringLiteral("使用 0 表示不限时，或输入秒数"));
    return;
  }
  const auto timeout_ms =
      timeout_seconds == 0
          ? std::chrono::milliseconds::zero()
          : std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::seconds(timeout_seconds));
  if (timeout_ms > services::kMaxWaitTimeout) {
    emitUsageFailure(QStringLiteral("等待参数无效"), QStringLiteral("超时时间超过 30 天上限"),
                     QStringLiteral("减小超时时间，或使用 0 表示不限时"));
    return;
  }

  const QString target_name = text(domain::to_string(target));
  const QString timeout_text =
      timeout_seconds == 0 ? QStringLiteral("不设超时")
                           : QStringLiteral("最多 %1 秒").arg(timeout_seconds);

  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("等待失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      return;
    }
    const QString serial = selected_serial_;
    runDemoAsync(QStringLiteral("等待设备进入 %1（%2）…").arg(target_name, timeout_text), 900,
                 [this, target_name, serial] {
                   appendLog(QStringLiteral("Device '%1' reached '%2' after 1 poll(s).")
                                 .arg(serial, target_name));
                   appendCompletionLog(
                       QStringLiteral("等待完成"),
                       QStringLiteral("设备 '%1' 已进入 '%2'（演示数据）").arg(serial, target_name),
                       QStringLiteral("success"));
                 });
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  runAsync<core::Result<services::WaitResult>>(
      QStringLiteral("等待设备进入 %1（%2）…").arg(target_name, timeout_text),
      [tools, observe, serial, target, timeout_ms] {
        services::DeviceService service;
        auto selected = service.select(serial, tools, observe);
        if (!selected.ok()) {
          return core::Result<services::WaitResult>{selected.error()};
        }
        services::WaitOptions options;
        options.tools = tools;
        options.process = observe;
        options.timeout = timeout_ms;
        options.poll_interval = std::chrono::milliseconds(500);
        return service.wait_for(selected.value().serial, target, options);
      },
      [this](core::Result<services::WaitResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("等待失败"), result.error());
          return;
        }
        const services::WaitResult& value = result.value();
        if (!value.devices.empty()) {
          adoptLiveDevices(value.devices, value.warnings, false);
        }
        appendWaitLog(value);
        if (value.reached) {
          appendCompletionLog(
              QStringLiteral("等待完成"),
              QStringLiteral("设备 '%1' 已进入 '%2'")
                  .arg(text(value.serial), text(domain::to_string(value.target))),
              QStringLiteral("success"));
        } else {
          appendCompletionLog(
              QStringLiteral("等待超时"),
              QStringLiteral("过去 %1 次观测后，设备 '%2' 仍未进入 '%3'")
                  .arg(QString::number(value.polls), text(value.serial),
                       text(domain::to_string(value.target))),
              QStringLiteral("warning"));
        }
      });
}

void AppBackend::enterFastboot() {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  if (selected_index_ < 0) {
    emitUsageFailure(QStringLiteral("无法重启"), QStringLiteral("请先选择设备"),
                     QStringLiteral("在页面右下角选择目标设备"));
    return;
  }
  const QString serial_text = selected_serial_;
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const nlohmann::json parameters = {{"target", "bootloader"}};

  if (demo_) {
    runDemoAsync(QStringLiteral("正在切换到 Fastboot…"), 900, [this, serial_text] {
      appendLog(QStringLiteral("Device '%1' reached 'fastboot' after 1 poll(s).")
                    .arg(serial_text));
      appendCompletionLog(
          QStringLiteral("Fastboot"),
          QStringLiteral("演示模式：已模拟将设备 '%1' 切换到 Fastboot").arg(serial_text),
          QStringLiteral("success"));
    });
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const std::optional<std::string> serial = selectedSerialBytes();
  runAsync<core::Result<services::WaitResult>>(
      QStringLiteral("正在重启到 Fastboot…"),
      [tools, observe, serial] {
        services::DeviceService service;
        auto selected = service.select(serial, tools, observe);
        if (!selected.ok()) {
          return core::Result<services::WaitResult>{selected.error()};
        }
        services::WaitOptions options;
        options.tools = tools;
        options.process = observe;
        options.timeout = std::chrono::seconds(60);
        options.poll_interval = std::chrono::milliseconds(500);
        return service.enter_fastboot(selected.value().serial, options);
      },
      [this, serial_text, snapshot, parameters](core::Result<services::WaitResult> result) {
        if (!result.ok()) {
          recordAction(snapshot, QStringLiteral("reboot"), parameters, false,
                       error_text(result.error()), {}, {}, {}, true);
          emitFailure(QStringLiteral("重启到 Fastboot 失败"), result.error(), true);
          if (smoke_) {
            finishSmoke();
          }
          return;
        }
        const services::WaitResult& value = result.value();
        if (!value.devices.empty()) {
          adoptLiveDevices(value.devices, value.warnings, false);
        }
        appendWaitLog(value);
        if (value.reached) {
          recordAction(snapshot, QStringLiteral("reboot"), parameters, true, {}, {}, {},
                       {}, true);
          appendCompletionLog(
              QStringLiteral("Fastboot"),
              QStringLiteral("设备 '%1' 已进入 Fastboot").arg(text(value.serial)),
              QStringLiteral("success"));
        } else {
          recordAction(snapshot, QStringLiteral("reboot"), parameters, false,
                       QStringLiteral("60 秒内未进入 Fastboot"), {}, {}, {}, true);
          appendCompletionLog(
              QStringLiteral("Fastboot 超时"),
              QStringLiteral("设备 '%1' 未在 60 秒内进入 Fastboot").arg(text(value.serial)),
              QStringLiteral("warning"));
        }
        if (smoke_) {
          finishSmoke();
        }
      },
      [this] {
        if (smoke_) {
          finishSmoke();
        }
      });
}

void AppBackend::quickAction(const QString& action) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  if (action == QStringLiteral("fastboot")) {
    enterFastboot();
    return;
  }

  domain::RebootTarget target = domain::RebootTarget::System;
  if (action == QStringLiteral("system")) {
    target = domain::RebootTarget::System;
  } else if (action == QStringLiteral("recovery")) {
    target = domain::RebootTarget::Recovery;
  } else if (action == QStringLiteral("fastbootd")) {
    target = domain::RebootTarget::Fastbootd;
  } else if (action == QStringLiteral("edl")) {
    emitFailure(QStringLiteral("不支持的重启目标"), domain::edl_reboot_unsupported_error());
    return;
  } else {
    emitUsageFailure(QStringLiteral("快捷操作"), QStringLiteral("未知的重启目标"),
                     QStringLiteral("请使用系统、Fastboot、FastbootD、Recovery 或 EDL"));
    return;
  }

  if (selected_index_ < 0) {
    emitUsageFailure(QStringLiteral("无法重启"), QStringLiteral("请先选择设备"),
                     QStringLiteral("在页面右下角选择目标设备"));
    return;
  }

  const QString label = reboot_label(target);
  const QString serial_text = selected_serial_;
  const QString target_token = text(domain::to_string(target));
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const nlohmann::json parameters = {{"target", bytes(target_token)}};

  if (demo_) {
    runDemoAsync(QStringLiteral("正在执行演示操作…"), 900,
                 [this, target, label, serial_text] {
                   appendLog(QStringLiteral("Demo: simulated reboot to '%1'.")
                                 .arg(text(domain::to_string(target))));
                   appendCompletionLog(QStringLiteral("重启完成"),
                                       QStringLiteral("演示模式：已模拟重启到 %1").arg(label),
                                       QStringLiteral("success"));
                 });
    return;
  }

  const auto tools = tools_;
  const auto processes = operationProcesses();
  const std::optional<std::string> serial = selectedSerialBytes();
  const std::string serial_bytes = bytes(serial_text);
  runAsync<core::Result<void>>(
      QStringLiteral("正在重启到 %1…").arg(label),
      [tools, processes, serial, serial_bytes, target] {
        services::RebootService service;
        services::RebootRequest request;
        request.serial = serial;
        request.target = target;
        request.confirmed = true;
        request.confirmation_token =
            services::reboot_confirmation_token(serial_bytes, target);
        return service.reboot(request, tools, processes);
      },
      [this, serial_text, target, target_token, label, snapshot, parameters](
          core::Result<void> result) {
        if (!result.ok()) {
          recordAction(snapshot, QStringLiteral("reboot"), parameters, false,
                       error_text(result.error()), {}, {}, {}, true);
          emitFailure(QStringLiteral("重启到 %1 失败").arg(label), result.error(), true);
          if (smoke_) {
            finishSmoke();
          }
          return;
        }
        recordAction(snapshot, QStringLiteral("reboot"), parameters, true, {}, {}, {},
                     {}, true);
        appendLog(QStringLiteral("Reboot completed: device '%1' to '%2'.")
                      .arg(serial_text, target_token));
        appendCompletionLog(
            QStringLiteral("重启完成"),
            QStringLiteral("设备 '%1' 已重启到 %2").arg(serial_text, label),
            QStringLiteral("success"));
        if (smoke_) {
          if (target == domain::RebootTarget::System) {
            smokeRebootFastbootd();
          } else {
            finishSmoke();
          }
        }
      },
      [this] {
        if (smoke_) {
          finishSmoke();
        }
      });
}

void AppBackend::prepareFlash(const QString& partition, const QString& image) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  const QString clean_partition = partition.trimmed();
  const QString clean_image = localPath(image);
  if (clean_partition.isEmpty()) {
    emitUsageFailure(QStringLiteral("刷写预检失败"), QStringLiteral("目标分区不能为空"),
                     QStringLiteral("例如 boot、boot_a 或 vendor_boot"));
    return;
  }
  if (clean_partition.startsWith(QLatin1Char('-')) ||
      clean_partition.contains(QLatin1Char(' ')) || clean_partition.contains(QLatin1Char('\t'))) {
    emitUsageFailure(QStringLiteral("刷写预检失败"), QStringLiteral("目标分区名无效"),
                     QStringLiteral("分区名不能以 '-' 开头，也不能包含空白"));
    return;
  }
  if (clean_image.isEmpty()) {
    emitUsageFailure(QStringLiteral("刷写预检失败"), QStringLiteral("请选择要刷入的镜像文件"),
                     QStringLiteral("选择 .img 或 .bin 文件"));
    return;
  }

  const std::filesystem::path image_path = platform::path_from_utf8(bytes(clean_image));
  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("刷写预检失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      return;
    }
    const QString serial = selected_serial_;
    runDemoAsync(QStringLiteral("正在刷入镜像…"), 900,
                 [this, serial, clean_partition, clean_image] {
                   appendLog(QStringLiteral(
                                 "Flash completed: partition '%1' on device '%2' (image %3).")
                                 .arg(clean_partition, serial, clean_image));
                   appendCompletionLog(
                       QStringLiteral("刷写完成"),
                       QStringLiteral("演示模式：已模拟将分区 '%1' 刷入设备 '%2'")
                           .arg(clean_partition, serial),
                       QStringLiteral("success"));
                 });
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto processes = operationProcesses();
  const std::optional<std::string> serial = selectedSerialBytes();
  const std::string partition_bytes = bytes(clean_partition);
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const nlohmann::json parameters = {{"partition", partition_bytes},
                                     {"image", bytes(clean_image)}};
  runAsync<DirectFlashOutcome>(
      QStringLiteral("正在预检并刷入镜像…"),
      [tools, observe, processes, serial, partition_bytes, image_path] {
        DirectFlashOutcome outcome;
        services::FlashService service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = partition_bytes;
        request.image = image_path;
        auto prepared = service.prepare_flash(request, tools, observe);
        if (!prepared.ok()) {
          outcome.phase = "prepare";
          outcome.result = core::Result<void>{prepared.error()};
          return outcome;
        }
        if (!prepared.value().image_fingerprint.has_value()) {
          outcome.phase = "prepare";
          outcome.result = core::Result<void>{core::Error{
              core::ErrorCode::Internal, "flash preparation produced no image fingerprint",
              "verify the image path and retry", {}}};
          return outcome;
        }
        const std::string actual_serial = prepared.value().device.serial;
        core::FileFingerprint expected = *prepared.value().image_fingerprint;
        outcome.initial = expected;
        outcome.final = expected;
        outcome.phase = "execute";
        request.confirmed = true;
        for (int attempt = 0; attempt < 3; ++attempt) {
          request.confirmation_token =
              services::flash_confirmation_token(actual_serial, partition_bytes, expected);
          auto result = service.flash(request, tools, processes);
          if (result.ok()) {
            outcome.final = expected;
            outcome.result = core::Result<void>{};
            return outcome;
          }
          if (result.error().code != core::ErrorCode::SafetyRefused) {
            outcome.result = result;
            return outcome;
          }
          const auto fresh = core::fingerprint_file(image_path);
          if (!fresh.ok()) {
            outcome.result = result;
            return outcome;
          }
          if (fresh.value().sha256 == expected.sha256 &&
              fresh.value().size == expected.size) {
            outcome.result = result;
            return outcome;
          }
          expected = fresh.value();
          outcome.drift = true;
          outcome.final = expected;
        }
        outcome.result = core::Result<void>{core::Error{
            core::ErrorCode::SafetyRefused,
            "image kept changing while flashing; the write was not executed",
            "stop modifying the image file and retry", {}}};
        return outcome;
      },
      [this, clean_image, clean_partition, snapshot, parameters](DirectFlashOutcome outcome) {
        if (!outcome.result.ok()) {
          recordAction(snapshot, QStringLiteral("flash"), parameters, false,
                       error_text(outcome.result.error()), clean_image,
                       text(outcome.initial.sha256), {}, true);
          const QString title = outcome.phase == "prepare" ? QStringLiteral("刷写预检失败")
                                                           : QStringLiteral("刷写失败");
          emitFailure(title, outcome.result.error(), true);
          return;
        }
        if (outcome.drift) {
          const QString message =
              QStringLiteral("镜像 SHA-256 在预检后发生变化，已按最新文件继续刷入");
          toastWarning(QStringLiteral("镜像 SHA-256 已变化"), message);
          appendLog(QStringLiteral("Warning: %1（原 %2 → 新 %3）")
                        .arg(message, text(outcome.initial.sha256),
                             text(outcome.final.sha256)));
        }
        const QString sha = text(outcome.final.sha256);
        recordAction(snapshot, QStringLiteral("flash"), parameters, true, {}, clean_image,
                     sha, {}, true);
        appendLog(QStringLiteral("Flash completed: partition '%1' on device '%2' (image %3).")
                      .arg(clean_partition, text(snapshot.serial), clean_image));
        appendCompletionLog(QStringLiteral("刷写完成"),
                            QStringLiteral("已将镜像刷入设备 '%1' 的分区 '%2'")
                                .arg(text(snapshot.serial), clean_partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::prepareErase(const QString& partition) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  const QString clean_partition = partition.trimmed();
  if (clean_partition.isEmpty()) {
    emitUsageFailure(QStringLiteral("擦除预检失败"), QStringLiteral("目标分区不能为空"),
                     QStringLiteral("例如 boot_a 或 userdata"));
    return;
  }
  if (clean_partition.startsWith(QLatin1Char('-')) ||
      clean_partition.contains(QLatin1Char(' ')) || clean_partition.contains(QLatin1Char('\t'))) {
    emitUsageFailure(QStringLiteral("擦除预检失败"), QStringLiteral("目标分区名无效"),
                     QStringLiteral("分区名不能以 '-' 开头，也不能包含空白"));
    return;
  }

  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("擦除预检失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      return;
    }
    const QString serial = selected_serial_;
    runDemoAsync(QStringLiteral("正在擦除分区…"), 900, [this, serial, clean_partition] {
      appendLog(QStringLiteral("Erase completed: partition '%1' on device '%2'.")
                    .arg(clean_partition, serial));
      appendCompletionLog(QStringLiteral("擦除完成"),
                          QStringLiteral("演示模式：已模拟擦除设备 '%1' 的分区 '%2'")
                              .arg(serial, clean_partition),
                          QStringLiteral("success"));
    });
    return;
  }

  const auto tools = tools_;
  const auto processes = operationProcesses();
  const std::optional<std::string> serial = selectedSerialBytes();
  const std::string partition_bytes = bytes(clean_partition);
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const nlohmann::json parameters = {{"partition", partition_bytes}};
  const std::string serial_bytes = bytes(selected_serial_);
  runAsync<core::Result<void>>(
      QStringLiteral("正在擦除分区…"),
      [tools, processes, serial, serial_bytes, partition_bytes] {
        services::FlashService service;
        services::EraseRequest request;
        request.serial = serial;
        request.partition = partition_bytes;
        request.confirmed = true;
        request.confirmation_token =
            services::erase_confirmation_token(serial.value_or(serial_bytes), partition_bytes);
        return service.erase(request, tools, processes);
      },
      [this, clean_partition, snapshot, parameters](core::Result<void> result) {
        if (!result.ok()) {
          recordAction(snapshot, QStringLiteral("erase"), parameters, false,
                       error_text(result.error()), {}, {}, {}, true);
          emitFailure(QStringLiteral("擦除失败"), result.error(), true);
          return;
        }
        recordAction(snapshot, QStringLiteral("erase"), parameters, true, {}, {}, {},
                     {}, true);
        appendLog(QStringLiteral("Erase completed: partition '%1' on device '%2'.")
                      .arg(clean_partition, text(snapshot.serial)));
        appendCompletionLog(QStringLiteral("擦除完成"),
                            QStringLiteral("已擦除设备 '%1' 的分区 '%2'")
                                .arg(text(snapshot.serial), clean_partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::prepareRestore(const QString& image) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  const QString clean_image = localPath(image);
  if (clean_image.isEmpty()) {
    emitUsageFailure(QStringLiteral("恢复预检失败"), QStringLiteral("请选择备份镜像"),
                     QStringLiteral("选择带 .ftbackup 清单的备份文件"));
    return;
  }
  const std::filesystem::path image_path = platform::path_from_utf8(bytes(clean_image));

  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("恢复预检失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      return;
    }
    const QString serial = selected_serial_;
    runDemoAsync(QStringLiteral("正在恢复备份…"), 900, [this, serial, clean_image] {
      appendLog(QStringLiteral("Restore completed: partition 'boot' on device '%1' (image %2).")
                    .arg(serial, clean_image));
      appendCompletionLog(
          QStringLiteral("恢复完成"),
          QStringLiteral("演示模式：已模拟将备份恢复到设备 '%1' 的分区 'boot'").arg(serial),
          QStringLiteral("success"));
    });
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto processes = operationProcesses();
  const std::optional<std::string> serial = selectedSerialBytes();
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  runAsync<DirectRestoreOutcome>(
      QStringLiteral("正在校验并恢复备份…"),
      [tools, observe, processes, serial, image_path] {
        DirectRestoreOutcome outcome;
        services::BackupService backup_service;
        auto verified = backup_service.verify(image_path);
        if (!verified.ok()) {
          outcome.phase = "prepare";
          outcome.result = core::Result<void>{verified.error()};
          return outcome;
        }
        services::FlashService flash_service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = verified.value().partition;
        request.image = image_path;
        auto prepared = flash_service.prepare_flash(request, tools, observe);
        if (!prepared.ok()) {
          outcome.phase = "prepare";
          outcome.result = core::Result<void>{prepared.error()};
          return outcome;
        }
        if (!prepared.value().image_fingerprint.has_value() ||
            prepared.value().image_fingerprint->sha256 !=
                verified.value().fingerprint.sha256) {
          outcome.phase = "prepare";
          outcome.result = core::Result<void>{core::Error{
              core::ErrorCode::IoError, "backup image changed after verification",
              "rerun restore; the image no longer matches its manifest", {}}};
          return outcome;
        }
        outcome.verified = verified.value();
        request.confirmed = true;
        request.confirmation_token = services::flash_confirmation_token(
            prepared.value().device.serial, verified.value().partition,
            *prepared.value().image_fingerprint);
        outcome.phase = "execute";
        outcome.result = flash_service.flash(request, tools, processes);
        return outcome;
      },
      [this, clean_image, snapshot](DirectRestoreOutcome outcome) {
        if (!outcome.result.ok()) {
          recordAction(snapshot, QStringLiteral("restore"),
                       nlohmann::json{{"image", bytes(clean_image)}}, false,
                       error_text(outcome.result.error()), clean_image, {}, {}, true);
          emitFailure(outcome.phase == "prepare" ? QStringLiteral("恢复预检失败")
                                                 : QStringLiteral("恢复失败"),
                      outcome.result.error(), true);
          return;
        }
        const QString partition = text(outcome.verified.partition);
        const QString sha = text(outcome.verified.fingerprint.sha256);
        recordAction(snapshot, QStringLiteral("restore"),
                     nlohmann::json{{"partition", bytes(partition)},
                                    {"image", bytes(clean_image)}},
                     true, {}, clean_image, sha, {}, true);
        appendLog(QStringLiteral("Restore completed: partition '%1' on device '%2' (image %3).")
                      .arg(partition, text(snapshot.serial), clean_image));
        appendCompletionLog(QStringLiteral("恢复完成"),
                            QStringLiteral("已将备份恢复到设备 '%1' 的分区 '%2'")
                                .arg(text(snapshot.serial), partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::runBackup(const QString& partition, const QString& image) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  const QString clean_partition = partition.trimmed();
  const QString clean_image = localPath(image);
  if (clean_partition.isEmpty()) {
    emitUsageFailure(QStringLiteral("备份失败"), QStringLiteral("源分区不能为空"),
                     QStringLiteral("例如 boot 或 vendor_boot"));
    return;
  }
  if (clean_partition.startsWith(QLatin1Char('-')) ||
      clean_partition.contains(QLatin1Char(' ')) || clean_partition.contains(QLatin1Char('\t'))) {
    emitUsageFailure(QStringLiteral("备份失败"), QStringLiteral("源分区名无效"),
                     QStringLiteral("分区名不能以 '-' 开头，也不能包含空白"));
    return;
  }
  if (clean_image.isEmpty()) {
    emitUsageFailure(QStringLiteral("备份失败"), QStringLiteral("请选择备份输出文件"),
                     QStringLiteral("选择一个 .img 输出路径"));
    return;
  }

  if (demo_) {
    if (selected_index_ < 0) {
      emitUsageFailure(QStringLiteral("备份失败"), QStringLiteral("请先选择设备"),
                       QStringLiteral("在页面右下角选择目标设备"));
      return;
    }
    const QString serial = selected_serial_;
    runDemoAsync(QStringLiteral("正在备份分区…"), 900,
                 [this, clean_partition, clean_image, serial] {
                   const QString manifest = clean_image + QStringLiteral(".ftbackup");
                   appendLog(QStringLiteral("Backup completed: partition '%1' from device '%2'.")
                                 .arg(clean_partition, serial));
                   appendLog(QStringLiteral("Image: %1 (67108864 bytes)").arg(clean_image));
                   appendLog(QStringLiteral("Manifest: %1").arg(manifest));
                   appendCompletionLog(
                       QStringLiteral("备份完成"),
                       QStringLiteral("分区 '%1' 已备份到 %2（演示数据）\n清单：%3")
                           .arg(clean_partition, clean_image, manifest),
                       QStringLiteral("success"));
                 });
    return;
  }

  const auto tools = tools_;
  const auto processes = operationProcesses();
  const auto serial = selectedSerialBytes();
  const std::string partition_bytes = bytes(clean_partition);
  const std::filesystem::path image_path = platform::path_from_utf8(bytes(clean_image));
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const nlohmann::json parameters = {{"partition", partition_bytes}};
  runAsync<core::Result<services::BackupResult>>(
      QStringLiteral("正在备份分区…"),
      [tools, processes, serial, partition_bytes, image_path] {
        services::BackupService service;
        services::BackupRequest request;
        request.serial = serial;
        request.partition = partition_bytes;
        request.image = image_path;
        return service.backup(request, tools, processes);
      },
      [this, snapshot, parameters, clean_image](core::Result<services::BackupResult> result) {
        if (!result.ok()) {
          recordAction(snapshot, QStringLiteral("backup"), parameters, false,
                       error_text(result.error()), clean_image, {}, {}, true);
          emitFailure(QStringLiteral("备份失败"), result.error(), true);
          return;
        }
        const services::BackupResult& value = result.value();
        recordAction(snapshot, QStringLiteral("backup"), parameters, true, {},
                     path_text(value.image), text(value.fingerprint.sha256), {}, true);
        appendLog(QStringLiteral("Backup completed: partition '%1' from device '%2'.")
                      .arg(text(value.partition), text(value.serial)));
        appendLog(QStringLiteral("Image: %1 (%2 bytes)")
                      .arg(path_text(value.image),
                           QString::number(static_cast<qulonglong>(value.fingerprint.size))));
        appendLog(QStringLiteral("Manifest: %1").arg(path_text(value.manifest)));
        appendLog(QStringLiteral("SHA-256: %1").arg(text(value.fingerprint.sha256)));
        appendCompletionLog(
            QStringLiteral("备份完成"),
            QStringLiteral("分区 '%1' 已备份到 %2\n清单：%3")
                .arg(text(value.partition), path_text(value.image), path_text(value.manifest)),
            QStringLiteral("success"));
      });
}

void AppBackend::verifyBackup(const QString& image) {
  if (busy_ || !started_ || recipeReplayBlocking()) {
    return;
  }
  const QString clean_image = localPath(image);
  if (clean_image.isEmpty()) {
    emitUsageFailure(QStringLiteral("校验失败"), QStringLiteral("请选择备份镜像"),
                     QStringLiteral("选择带 .ftbackup 清单的备份文件"));
    return;
  }
  const std::filesystem::path image_path = platform::path_from_utf8(bytes(clean_image));

  if (demo_) {
    runDemoAsync(QStringLiteral("正在校验备份…"), 450, [this, clean_image] {
      appendLog(QStringLiteral("Backup is valid: %1").arg(clean_image));
      appendCompletionLog(QStringLiteral("校验通过"),
                          QStringLiteral("备份镜像与清单一致（演示数据）：%1").arg(clean_image),
                          QStringLiteral("success"));
    });
    return;
  }

  runAsync<core::Result<services::VerifyResult>>(
      QStringLiteral("正在校验备份…"),
      [image_path] {
        services::BackupService service;
        return service.verify(image_path);
      },
      [this, clean_image](core::Result<services::VerifyResult> result) {
        if (!result.ok()) {
          recordAction(aiDeviceSnapshot(), QStringLiteral("verify"),
                       nlohmann::json{{"image", bytes(clean_image)}}, false,
                       error_text(result.error()), clean_image, {}, {}, false);
          emitFailure(QStringLiteral("校验失败"), result.error(), true);
          return;
        }
        const services::VerifyResult& value = result.value();
        ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
        if (snapshot.serial != value.serial) {
          snapshot = {};
          snapshot.connected = true;
          snapshot.serial = value.serial;
        }
        recordAction(snapshot, QStringLiteral("verify"),
                     nlohmann::json{{"image", bytes(clean_image)},
                                    {"partition", value.partition}},
                     true, {}, path_text(value.image), text(value.fingerprint.sha256), {},
                     false);
        appendLog(QStringLiteral("Backup is valid: %1").arg(path_text(value.image)));
        appendLog(QStringLiteral("Partition: %1, source serial: %2, size: %3 bytes")
                      .arg(text(value.partition), text(value.serial),
                           QString::number(static_cast<qulonglong>(value.fingerprint.size))));
        appendLog(QStringLiteral("SHA-256: %1").arg(text(value.fingerprint.sha256)));
        appendLog(QStringLiteral("Manifest: %1").arg(path_text(value.manifest)));
        appendCompletionLog(
            QStringLiteral("校验通过"),
            QStringLiteral("镜像与清单一致\n分区：%1\nSHA-256：%2\n清单：%3")
                .arg(text(value.partition), text(value.fingerprint.sha256),
                     path_text(value.manifest)),
            QStringLiteral("success"));
      });
}

QString AppBackend::localPath(const QString& value) const {
  QString cleaned = value.trimmed();
  if (cleaned == QStringLiteral("~")) {
    return QDir::homePath();
  }
  if (cleaned.startsWith(QStringLiteral("~/"))) {
    return QDir::homePath() + cleaned.mid(1);
  }
  if (cleaned.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
    const QUrl url(cleaned);
    if (url.isLocalFile()) {
      return url.toLocalFile();
    }
  }
  return cleaned;
}

void AppBackend::openLicense(const QString& file_name) {
  if (file_name.isEmpty() || file_name.contains(QLatin1Char('/')) ||
      file_name.contains(QLatin1Char('\\')) || file_name == QStringLiteral(".") ||
      file_name == QStringLiteral("..")) {
    emit completionMessage(QStringLiteral("许可证文件不可用"),
                           QStringLiteral("许可证文件名无效"), QStringLiteral("warning"));
    return;
  }

  const QString app_dir = QCoreApplication::applicationDirPath();
  const QString source_root = QDir::cleanPath(app_dir + QStringLiteral("/../.."));
  QStringList candidates;
  for (const QString& relative : {QStringLiteral("/licenses"), QStringLiteral("/../licenses"),
                                  QStringLiteral("/../../licenses")}) {
    candidates << QDir::cleanPath(app_dir + relative + QLatin1Char('/') + file_name);
  }
  if (file_name == QStringLiteral("LGPL-3.0.txt")) {
    candidates << source_root + QStringLiteral("/third_party/qt/LGPL-3.0.txt");
  } else if (file_name == QStringLiteral("nlohmann-LICENSE.MIT")) {
    candidates << source_root + QStringLiteral("/third_party/nlohmann/LICENSE.MIT");
  } else if (file_name == QStringLiteral("NOTICE.txt")) {
    candidates << source_root + QStringLiteral("/packaging/NOTICE.txt");
  }

  for (const QString& candidate : candidates) {
    if (!QFileInfo(candidate).isFile()) {
      continue;
    }
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(candidate))) {
      return;
    }
    emit completionMessage(QStringLiteral("无法打开许可证"),
                           QStringLiteral("系统未提供可打开该文件的应用"),
                           QStringLiteral("warning"));
    return;
  }
  emit completionMessage(QStringLiteral("许可证文件不可用"),
                         QStringLiteral("许可证文件仅在发布包中提供"), QStringLiteral("warning"));
}

void AppBackend::reloadDeviceBook() {
  std::string load_error;
  const std::vector<ft::ai::DeviceBookRecord> records =
      ft::ai::load_device_records(ai_->paths(), &load_error);
  QVariantList items;
  QHash<QString, QVariantMap> devices;
  for (const ft::ai::DeviceBookRecord& record : records) {
    const QString serial = text(record.serial);
    QVariantMap item;
    item.insert(QStringLiteral("id"), text(record.id));
    item.insert(QStringLiteral("time"), text(record.time));
    item.insert(QStringLiteral("serial"), serial);
    item.insert(QStringLiteral("model"), text(record.model));
    item.insert(QStringLiteral("codename"), text(record.codename));
    item.insert(QStringLiteral("build"), text(record.build));
    item.insert(QStringLiteral("slot"), text(record.slot));
    item.insert(QStringLiteral("action"), text(record.action));
    item.insert(QStringLiteral("actionLabel"), action_label_zh(record.action));
    item.insert(QStringLiteral("parametersText"), parameters_text(record.parameters));
    item.insert(QStringLiteral("result"), text(record.result));
    item.insert(QStringLiteral("resultLabel"), result_label_zh(record.result));
    item.insert(QStringLiteral("failed"), record.result == "failed");
    item.insert(QStringLiteral("error"), text(record.error));
    item.insert(QStringLiteral("file"), text(record.file));
    item.insert(QStringLiteral("sha256"), text(record.sha256));
    item.insert(QStringLiteral("note"), text(record.note));
    item.insert(QStringLiteral("shareText"), text(ft::ai::device_book_share_card(record)));
    items.append(item);

    QVariantMap device = devices.value(serial);
    device.insert(QStringLiteral("serial"), serial);
    if (!record.model.empty()) {
      device.insert(QStringLiteral("model"), text(record.model));
    }
    if (!record.codename.empty()) {
      device.insert(QStringLiteral("codename"), text(record.codename));
    }
    device.insert(QStringLiteral("count"), device.value(QStringLiteral("count")).toInt() + 1);
    device.insert(QStringLiteral("lastTime"), text(record.time));
    device.insert(QStringLiteral("lastActionLabel"), action_label_zh(record.action));
    device.insert(QStringLiteral("lastResult"), text(record.result));
    device.insert(QStringLiteral("lastResultLabel"), result_label_zh(record.result));
    device.insert(QStringLiteral("lastFailed"), record.result == "failed");
    devices.insert(serial, device);
  }
  QVariantList device_list;
  for (auto iterator = devices.begin(); iterator != devices.end(); ++iterator) {
    device_list.append(iterator.value());
  }
  std::sort(device_list.begin(), device_list.end(), [](const QVariant& left, const QVariant& right) {
    return left.toMap().value(QStringLiteral("lastTime")).toString() >
           right.toMap().value(QStringLiteral("lastTime")).toString();
  });
  device_book_records_ = std::move(items);
  device_book_devices_ = std::move(device_list);
  emit deviceBookChanged();
}

void AppBackend::refreshDeviceBook() { reloadDeviceBook(); }

ft::ai::DeviceBookRecord AppBackend::makeBookRecord(
    const ft::ai::DeviceSnapshot& snapshot, const QString& action,
    const nlohmann::json& parameters, bool success, const QString& error,
    const QString& file, const QString& sha256, const QString& note) const {
  ft::ai::DeviceBookRecord record;
  record.serial = snapshot.serial;
  record.model = snapshot.model;
  record.codename = snapshot.codename;
  record.build = snapshot.build;
  record.slot = snapshot.ab_slot;
  record.action = bytes(action);
  record.parameters = parameters.is_object() ? parameters : nlohmann::json::object();
  record.result = success ? "success" : "failed";
  record.error = bytes(error);
  record.file = bytes(file);
  record.sha256 = bytes(sha256);
  record.note = bytes(note);
  return record;
}

void AppBackend::recordAction(const ft::ai::DeviceSnapshot& snapshot,
                              const QString& action, const nlohmann::json& parameters,
                              bool success, const QString& error, const QString& file,
                              const QString& sha256, const QString& note,
                              bool allow_recipe) {
  const ft::ai::DeviceBookRecord record =
      makeBookRecord(snapshot, action, parameters, success, error, file, sha256, note);
  if (record.serial.empty()) {
    appendLog(QStringLiteral("设备病历本跳过无序列号的操作：%1").arg(action));
  } else {
    const ft::ai::DeviceBookResult appended =
        ft::ai::append_device_record(ai_->paths(), record);
    if (!appended.ok) {
      appendLog(QStringLiteral("设备病历本写入失败：%1").arg(text(appended.error)));
    } else {
      reloadDeviceBook();
    }
  }
  if (!allow_recipe || !recipe_recording_ || !success || record.serial.empty() ||
      recipe_replay_active_) {
    return;
  }
  if (!ft::ai::append_recipe_action(recipe_draft_step_data_, recipe_draft_files_,
                                    bytes(action), parameters, record.file,
                                    record.sha256, record.note)) {
    if (action == QStringLiteral("flash")) {
      appendLog(QStringLiteral("配方录制跳过缺少镜像与 SHA-256 的刷入步骤"));
    }
    return;
  }
  recipe_draft_steps_ = recipeStepVariants(recipe_draft_step_data_);
  emit recipeDraftChanged();
}

void AppBackend::generateDiagnostics(const QString& trigger, const QString& tool,
                                     const QString& command, const QString& error) {
  ft::ai::DiagnosticContext context;
  context.app_version = std::string(core::version());
  context.trigger = bytes(trigger.trimmed().isEmpty() ? QStringLiteral("manual")
                                                      : trigger.trimmed());
  context.failing_tool = bytes(tool);
  context.failing_command = bytes(command);
  context.error = bytes(error);
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  try {
    context.device = nlohmann::json::parse(ft::ai::device_snapshot_json(snapshot));
  } catch (const std::exception&) {
    context.device = nlohmann::json::object();
  }
  context.packages = qjson_to_nlohmann(QJsonDocument(ai_->recentPackages()));
  context.recent_log_lines.reserve(static_cast<std::size_t>(log_lines_.size()));
  for (const QString& line : log_lines_) {
    context.recent_log_lines.push_back(bytes(line));
  }
  const ft::ai::DiagnosticsResult result =
      ft::ai::create_diagnostics_zip(ai_->paths(), context);
  if (!result.ok) {
    emit completionMessage(QStringLiteral("生成诊断包失败"), text(result.error),
                           QStringLiteral("error"));
    return;
  }
  last_diagnostics_path_ = text(platform::path_to_utf8(result.zip_path));
  emit diagnosticsChanged();
  appendLog(QStringLiteral("诊断包已生成：%1").arg(last_diagnostics_path_));
  emit diagnosticsGenerated(
      last_diagnostics_path_,
      QStringLiteral("已保存到 %1\n内容已脱敏（API Key、token、GitHub 信息、cookie、密码、"
                     "设备序列号），默认不会上传")
          .arg(last_diagnostics_path_));
}

void AppBackend::exportDeviceBook(const QString& value) {
  const QString destination = localPath(value);
  if (destination.isEmpty()) {
    emit completionMessage(QStringLiteral("导出设备档案失败"),
                           QStringLiteral("请选择导出文件"), QStringLiteral("warning"));
    return;
  }
  const ft::ai::DeviceBookResult result = ft::ai::export_device_book(
      ai_->paths(), platform::path_from_utf8(bytes(destination)));
  if (!result.ok) {
    emit completionMessage(QStringLiteral("导出设备档案失败"),
                           text(result.error), QStringLiteral("error"));
    return;
  }
  emit completionMessage(QStringLiteral("设备档案已导出"),
                         QStringLiteral("已导出到 %1").arg(destination),
                         QStringLiteral("success"));
}

void AppBackend::importDeviceBook(const QString& value) {
  const QString source = localPath(value);
  if (source.isEmpty()) {
    emit completionMessage(QStringLiteral("导入设备档案失败"),
                           QStringLiteral("请选择导入文件"), QStringLiteral("warning"));
    return;
  }
  const ft::ai::DeviceBookImportResult result = ft::ai::import_device_book(
      ai_->paths(), platform::path_from_utf8(bytes(source)));
  reloadDeviceBook();
  if (!result.ok) {
    emit completionMessage(QStringLiteral("导入设备档案失败"),
                           text(result.error), QStringLiteral("error"));
    return;
  }
  QString message = QStringLiteral("已导入 %1 条记录").arg(result.imported);
  if (result.skipped > 0) {
    message += QStringLiteral("，跳过 %1 条").arg(result.skipped);
  }
  if (!result.error.empty()) {
    message += QStringLiteral("（") + text(result.error) + QStringLiteral("）");
  }
  emit completionMessage(QStringLiteral("设备档案导入完成"), message,
                         result.skipped > 0 ? QStringLiteral("warning")
                                            : QStringLiteral("success"));
}

void AppBackend::reloadRecipes() {
  std::string load_error;
  QVariantList list;
  for (const ft::ai::Recipe& recipe : ft::ai::load_recipes(ai_->paths(), &load_error)) {
    QVariantMap item;
    item.insert(QStringLiteral("id"), text(recipe.id));
    item.insert(QStringLiteral("name"), text(recipe.name));
    item.insert(QStringLiteral("note"), text(recipe.note));
    item.insert(QStringLiteral("stepCount"), static_cast<int>(recipe.steps.size()));
    item.insert(QStringLiteral("deviceSummary"),
                text(ft::ai::recipe_device_match_summary(recipe.device)));
    list.append(item);
  }
  recipes_ = std::move(list);
  emit recipesChanged();
}

void AppBackend::refreshRecipes() { reloadRecipes(); }

QVariantList AppBackend::recipeStepVariants(
    const std::vector<ft::ai::RecipeStep>& steps) const {
  QVariantList list;
  for (std::size_t index = 0; index < steps.size(); ++index) {
    const ft::ai::RecipeStep& step = steps[index];
    QVariantMap item;
    item.insert(QStringLiteral("index"), static_cast<int>(index));
    item.insert(QStringLiteral("tool"), text(step.tool));
    item.insert(QStringLiteral("toolLabel"), text(ft::ai::tool_display_name(step.tool)));
    item.insert(QStringLiteral("summary"), text(ft::ai::recipe_step_summary(step)));
    item.insert(QStringLiteral("argumentsText"), parameters_text(step.arguments));
    item.insert(QStringLiteral("note"), text(step.note));
    list.append(item);
  }
  return list;
}

QVariantMap AppBackend::recipeReplayDeviceMap() const {
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  QVariantMap device;
  device.insert(QStringLiteral("connected"), snapshot.connected);
  device.insert(QStringLiteral("serial"), text(snapshot.serial));
  device.insert(QStringLiteral("model"),
                snapshot.model.empty() ? (details_pending_ ? QStringLiteral("读取中")
                                                           : QStringLiteral("—"))
                                       : text(snapshot.model));
  device.insert(QStringLiteral("codename"),
                snapshot.codename.empty() ? (details_pending_ ? QStringLiteral("读取中")
                                                              : QStringLiteral("—"))
                                          : text(snapshot.codename));
  device.insert(QStringLiteral("mode"), text(snapshot.mode));
  device.insert(QStringLiteral("state"), text(snapshot.state));
  QString slot = text(snapshot.ab_slot);
  if (slot.isEmpty()) {
    for (const QVariant& row_value : right_details_) {
      const QVariantMap row = row_value.toMap();
      if (row.value(QStringLiteral("label")).toString() == QStringLiteral("当前槽位")) {
        const QString value = row.value(QStringLiteral("value")).toString();
        if (!is_unknown_device_value(value)) {
          slot = value;
        }
        break;
      }
    }
  }
  if (slot.isEmpty()) {
    for (const QVariant& row_value : left_details_) {
      const QVariantMap row = row_value.toMap();
      if (row.value(QStringLiteral("label")).toString() ==
          QStringLiteral("A/B 分区")) {
        const QString value = row.value(QStringLiteral("value")).toString();
        const qsizetype marker = value.indexOf(QStringLiteral("槽 "));
        if (marker >= 0 && !is_unknown_device_value(value)) {
          slot = value.mid(marker + 2).trimmed();
        }
        break;
      }
    }
  }
  if (slot.isEmpty()) {
    slot = details_pending_ ? QStringLiteral("读取中") : QStringLiteral("—");
  }
  device.insert(QStringLiteral("slot"), slot);
  return device;
}

QVariantMap AppBackend::recipeReplayState() const {
  QVariantMap map;
  if (recipe_replay_recipe_.has_value()) {
    const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
    map.insert(QStringLiteral("id"), text(recipe.id));
    map.insert(QStringLiteral("name"), text(recipe.name));
    map.insert(QStringLiteral("deviceSummary"),
               text(ft::ai::recipe_device_match_summary(recipe.device)));
    map.insert(QStringLiteral("stepCount"), static_cast<int>(recipe.steps.size()));
  }
  map.insert(QStringLiteral("prepared"), recipe_replay_prepared_);
  map.insert(QStringLiteral("valid"), recipe_replay_check_.ok);
  map.insert(QStringLiteral("active"), recipe_replay_active_);
  map.insert(QStringLiteral("confirming"), pending_recipe_confirm_.has_value());
  map.insert(QStringLiteral("finished"), recipe_replay_finished_);
  map.insert(QStringLiteral("failed"), recipe_replay_failed_);
  map.insert(QStringLiteral("error"), text(recipe_replay_check_.error));
  map.insert(QStringLiteral("currentStep"), recipe_replay_index_);
  map.insert(QStringLiteral("device"), recipeReplayDeviceMap());
  QVariantList warnings;
  for (const std::string& warning : recipe_replay_check_.warnings) {
    warnings.append(text(warning));
  }
  map.insert(QStringLiteral("warnings"), warnings);

  QVariantList files;
  for (std::size_t index = 0; index < recipe_replay_check_.files.size(); ++index) {
    const ft::ai::RecipeFileCheck& file = recipe_replay_check_.files[index];
    QVariantMap item;
    item.insert(QStringLiteral("index"), static_cast<int>(index));
    item.insert(QStringLiteral("recipePath"), text(file.recipe_path));
    item.insert(QStringLiteral("path"), text(file.path));
    item.insert(QStringLiteral("expectedSha256"), text(file.expected_sha256));
    item.insert(QStringLiteral("actualSha256"), text(file.actual_sha256));
    item.insert(QStringLiteral("size"), static_cast<qlonglong>(file.size));
    item.insert(QStringLiteral("ok"), file.ok);
    item.insert(QStringLiteral("matched"), file.matched);
    item.insert(QStringLiteral("overridden"), file.overridden);
    item.insert(QStringLiteral("warning"), text(file.warning));
    item.insert(QStringLiteral("error"), text(file.error));
    QString status = QStringLiteral("pending");
    if (!file.ok) {
      status = file.error.find("不存在") != std::string::npos ? QStringLiteral("missing")
                                                              : QStringLiteral("unreadable");
    } else if (file.matched) {
      status = QStringLiteral("matched");
    } else {
      status = QStringLiteral("mismatch");
    }
    item.insert(QStringLiteral("status"), status);
    files.append(item);
  }
  map.insert(QStringLiteral("files"), files);

  QVariantList steps;
  if (recipe_replay_recipe_.has_value()) {
    const auto& source_steps = recipe_replay_recipe_->steps;
    const bool step_failure = recipe_replay_finished_ && recipe_replay_failed_ &&
                              recipe_replay_check_.ok;
    for (std::size_t index = 0; index < source_steps.size(); ++index) {
      QVariantMap item;
      item.insert(QStringLiteral("index"), static_cast<int>(index));
      item.insert(QStringLiteral("summary"),
                  text(ft::ai::recipe_step_summary(source_steps[index])));
      item.insert(QStringLiteral("tool"), text(source_steps[index].tool));
      item.insert(QStringLiteral("riskLevel"),
                  ft::ai::recipe_step_is_high_risk(source_steps[index])
                      ? QStringLiteral("高")
                      : QStringLiteral("中"));
      QString status = QStringLiteral("pending");
      if (index < static_cast<std::size_t>(recipe_replay_index_)) {
        status = QStringLiteral("completed");
      } else if (index == static_cast<std::size_t>(recipe_replay_index_) &&
                 recipe_replay_active_) {
        status = QStringLiteral("running");
      } else if (index == static_cast<std::size_t>(recipe_replay_index_) &&
                 step_failure) {
        status = QStringLiteral("error");
      } else if (recipe_replay_prepared_) {
        status = QStringLiteral("ready");
      } else {
        status = QStringLiteral("blocked");
      }
      item.insert(QStringLiteral("status"), status);
      steps.append(item);
    }
  }
  map.insert(QStringLiteral("steps"), steps);
  return map;
}

void AppBackend::loadRecipe(const QString& id) {
  if (recipeReplayBlocking()) {
    setRecipeMessage(QStringLiteral("配方回放进行中，不能切换配方"), true);
    return;
  }
  const QString clean_id = id.trimmed();
  if (clean_id.isEmpty()) {
    setRecipeMessage(QStringLiteral("配方 id 为空"), true);
    return;
  }
  const ft::ai::RecipeLoadResult loaded =
      ft::ai::load_recipe(ai_->paths(), bytes(clean_id));
  if (!loaded.ok) {
    setRecipeMessage(QStringLiteral("读取配方失败：") + text(loaded.error), true);
    return;
  }
  const ft::ai::Recipe& recipe = loaded.recipe;
  QVariantMap detail;
  detail.insert(QStringLiteral("id"), text(recipe.id));
  detail.insert(QStringLiteral("name"), text(recipe.name));
  detail.insert(QStringLiteral("note"), text(recipe.note));
  detail.insert(QStringLiteral("version"), recipe.version);
  detail.insert(QStringLiteral("model"), text(recipe.device.model));
  detail.insert(QStringLiteral("codename"), text(recipe.device.codename));
  detail.insert(QStringLiteral("build"), text(recipe.device.build));
  detail.insert(QStringLiteral("deviceSummary"),
                text(ft::ai::recipe_device_match_summary(recipe.device)));
  detail.insert(QStringLiteral("steps"), recipeStepVariants(recipe.steps));
  QVariantList files;
  for (const ft::ai::RecipeFile& file : recipe.files) {
    QVariantMap item;
    item.insert(QStringLiteral("path"), text(file.path));
    item.insert(QStringLiteral("sha256"), text(file.sha256));
    files.append(item);
  }
  detail.insert(QStringLiteral("files"), files);
  recipe_detail_ = std::move(detail);
  recipe_replay_recipe_.reset();
  recipe_replay_prepared_ = false;
  recipe_replay_active_ = false;
  recipe_replay_finished_ = false;
  recipe_replay_failed_ = false;
  recipe_replay_index_ = 0;
  recipe_replay_check_ = {};
  recipe_replay_selected_paths_.clear();
  pending_recipe_confirm_.reset();
  recipe_replay_after_wait_.reset();
  recipe_replay_cancel_.reset();
  recipe_replay_wait_in_flight_ = false;
  recipe_replay_cancel_requested_ = false;
  recipe_replay_ = recipeReplayState();
  emit recipeDetailChanged();
  emit recipeReplayChanged();
  setRecipeMessage({}, false);
}

void AppBackend::setRecipeMessage(const QString& message, bool error) {
  if (recipe_message_ == message && recipe_message_error_ == error) {
    return;
  }
  recipe_message_ = message;
  recipe_message_error_ = error;
  emit recipeMessageChanged();
}

void AppBackend::startRecipeRecording() {
  if (recipe_recording_) {
    return;
  }
  if (busy_ || recipeReplayBlocking()) {
    setRecipeMessage(QStringLiteral("当前有操作或配方回放进行中，无法开始录制"), true);
    return;
  }
  recipe_draft_step_data_.clear();
  recipe_draft_files_.clear();
  recipe_draft_steps_.clear();
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  recipe_draft_model_ = text(snapshot.model);
  recipe_draft_codename_ = text(snapshot.codename);
  recipe_draft_build_ = text(snapshot.build);
  recipe_draft_device_ = QVariantMap{
      {QStringLiteral("model"), recipe_draft_model_},
      {QStringLiteral("codename"), recipe_draft_codename_},
      {QStringLiteral("build"), recipe_draft_build_},
  };
  recipe_recording_ = true;
  appendLog(QStringLiteral("配方录制已开始"));
  emit recipeRecordingChanged();
  emit recipeDraftChanged();
  setRecipeMessage(QStringLiteral("正在录制配方，执行刷机动作后会自动记录步骤"), false);
}

void AppBackend::stopRecipeRecording() {
  if (!recipe_recording_) {
    return;
  }
  recipe_recording_ = false;
  appendLog(QStringLiteral("配方录制已停止，共 %1 步")
                .arg(recipe_draft_step_data_.size()));
  emit recipeRecordingChanged();
  setRecipeMessage(recipe_draft_step_data_.empty()
                       ? QStringLiteral("录制已停止，但还没有可保存的步骤")
                       : QStringLiteral("录制已停止，可以保存配方"),
                   false);
}

void AppBackend::discardRecipeDraft() {
  if (recipe_recording_) {
    recipe_recording_ = false;
    emit recipeRecordingChanged();
  }
  recipe_draft_step_data_.clear();
  recipe_draft_files_.clear();
  recipe_draft_steps_.clear();
  recipe_draft_model_.clear();
  recipe_draft_codename_.clear();
  recipe_draft_build_.clear();
  recipe_draft_device_.clear();
  emit recipeDraftChanged();
  setRecipeMessage(QStringLiteral("已丢弃配方草稿"), false);
}

void AppBackend::saveRecipeDraft(const QString& name, const QString& note,
                                 const QString& model, const QString& codename,
                                 const QString& build) {
  if (recipe_recording_) {
    setRecipeMessage(QStringLiteral("请先停止录制再保存配方"), true);
    return;
  }
  if (recipe_draft_step_data_.empty()) {
    setRecipeMessage(QStringLiteral("配方草稿为空，请先录制至少一个动作"), true);
    return;
  }
  ft::ai::Recipe recipe;
  recipe.name = bytes(name.trimmed());
  recipe.note = bytes(note.trimmed());
  recipe.device.model = bytes(model.trimmed());
  recipe.device.codename = bytes(codename.trimmed());
  recipe.device.build = bytes(build.trimmed());
  recipe.files = recipe_draft_files_;
  recipe.steps = recipe_draft_step_data_;
  const ft::ai::RecipeOperationResult saved =
      ft::ai::save_recipe(ai_->paths(), std::move(recipe));
  if (!saved.ok) {
    setRecipeMessage(QStringLiteral("保存配方失败：") + text(saved.error), true);
    return;
  }
  recipe_draft_step_data_.clear();
  recipe_draft_files_.clear();
  recipe_draft_steps_.clear();
  recipe_draft_model_.clear();
  recipe_draft_codename_.clear();
  recipe_draft_build_.clear();
  recipe_draft_device_.clear();
  emit recipeDraftChanged();
  reloadRecipes();
  loadRecipe(text(saved.recipe.id));
  setRecipeMessage(QStringLiteral("配方已保存：") + text(saved.recipe.name), false);
  appendLog(QStringLiteral("配方已保存：%1").arg(text(saved.recipe.name)));
}

void AppBackend::importRecipe(const QString& value) {
  if (recipeReplayBlocking()) {
    setRecipeMessage(QStringLiteral("配方回放进行中，不能导入配方"), true);
    return;
  }
  const QString source = localPath(value);
  if (source.isEmpty()) {
    setRecipeMessage(QStringLiteral("请选择要导入的配方 JSON 文件"), true);
    return;
  }
  const ft::ai::RecipeOperationResult imported = ft::ai::import_recipe_file(
      ai_->paths(), platform::path_from_utf8(bytes(source)));
  if (!imported.ok) {
    setRecipeMessage(QStringLiteral("导入配方失败：") + text(imported.error), true);
    return;
  }
  reloadRecipes();
  loadRecipe(text(imported.recipe.id));
  setRecipeMessage(QStringLiteral("已导入配方：") + text(imported.recipe.name), false);
  appendLog(QStringLiteral("配方已导入：%1").arg(text(imported.recipe.name)));
}

void AppBackend::exportRecipe(const QString& id, const QString& value) {
  const QString destination = localPath(value);
  if (destination.isEmpty()) {
    setRecipeMessage(QStringLiteral("请选择配方导出位置"), true);
    return;
  }
  const ft::ai::RecipeLoadResult loaded =
      ft::ai::load_recipe(ai_->paths(), bytes(id.trimmed()));
  if (!loaded.ok) {
    setRecipeMessage(QStringLiteral("读取配方失败：") + text(loaded.error), true);
    return;
  }
  const ft::ai::RecipeOperationResult exported = ft::ai::export_recipe_file(
      loaded.recipe, platform::path_from_utf8(bytes(destination)));
  if (!exported.ok) {
    setRecipeMessage(QStringLiteral("导出配方失败：") + text(exported.error), true);
    return;
  }
  setRecipeMessage(QStringLiteral("配方已导出到 ") + destination, false);
  appendLog(QStringLiteral("配方已导出：%1").arg(destination));
}

bool AppBackend::cloudBusy() const {
  const OfficialClient* client = ai_ != nullptr ? ai_->officialClient() : nullptr;
  return client != nullptr && client->shareBusy();
}

void AppBackend::setCloudMessage(const QString& message, bool error) {
  if (cloud_message_ == message && cloud_message_error_ == error) {
    return;
  }
  cloud_message_ = message;
  cloud_message_error_ = error;
  emit cloudChanged();
}

void AppBackend::resetCloudImport() {
  cloud_import_recipe_json_.clear();
  cloud_import_bindings_.clear();
  if (!cloud_import_.isEmpty()) {
    cloud_import_ = {};
    emit cloudImportChanged();
  }
}

void AppBackend::cloudUploadRecipe(const QString& id) {
  if (cloudBusy()) {
    setCloudMessage(QStringLiteral("云端请求正在处理，请稍候"), true);
    return;
  }
  if (recipeReplayBlocking()) {
    setCloudMessage(QStringLiteral("配方回放进行中，不能分享配方"), true);
    return;
  }
  const ft::ai::RecipeLoadResult loaded =
      ft::ai::load_recipe(ai_->paths(), bytes(id.trimmed()));
  if (!loaded.ok) {
    setCloudMessage(QStringLiteral("读取配方失败：") + text(loaded.error), true);
    return;
  }
  const ft::ai::ShareBodyResult body = ft::ai::build_recipe_share_body(loaded.recipe);
  if (!body.ok) {
    setCloudMessage(QStringLiteral("无法分享配方：") + text(body.error), true);
    return;
  }
  cloud_last_share_code_.clear();
  emit cloudChanged();
  setCloudMessage(QStringLiteral("正在上传配方分享…"), false);
  ai_->officialClient()->uploadRecipeShare(text(body.body));
}

void AppBackend::cloudRefreshShares() {
  if (cloudBusy() || ai_ == nullptr || ai_->officialClient() == nullptr) {
    return;
  }
  ai_->officialClient()->listRecipeShares();
}

void AppBackend::cloudFetchRecipe(const QString& share_code) {
  if (cloudBusy()) {
    setCloudMessage(QStringLiteral("云端请求正在处理，请稍候"), true);
    return;
  }
  const QString code = share_code.trimmed();
  if (!ft::ai::valid_share_code(bytes(code))) {
    setCloudMessage(QStringLiteral("分享码格式无效，应为 rc_ 加 22 位字符"), true);
    return;
  }
  resetCloudImport();
  setCloudMessage(QStringLiteral("正在获取共享配方…"), false);
  ai_->officialClient()->fetchSharedRecipe(code);
}

void AppBackend::cloudBindRecipeFile(const QString& sha256, const QString& value) {
  const QString path = localPath(value);
  if (path.isEmpty()) {
    setCloudMessage(QStringLiteral("请选择本机文件"), true);
    return;
  }
  const std::string sha = bytes(sha256.trimmed().toLower());
  QVariantList files = cloud_import_.value(QStringLiteral("files")).toList();
  bool found = false;
  for (int index = 0; index < files.size(); ++index) {
    QVariantMap entry = files.at(index).toMap();
    if (entry.value(QStringLiteral("sha256")).toString() != text(sha)) {
      continue;
    }
    found = true;
    const auto fingerprint = core::fingerprint_file(platform::path_from_utf8(bytes(path)));
    if (!fingerprint.ok()) {
      setCloudMessage(QStringLiteral("无法读取所选文件：") + text(fingerprint.error().message),
                      true);
      return;
    }
    if (text(fingerprint.value().sha256).compare(text(sha), Qt::CaseInsensitive) != 0) {
      setCloudMessage(QStringLiteral("所选文件的 SHA-256 与配方不一致，请选择匹配的文件"), true);
      return;
    }
    cloud_import_bindings_[sha] = bytes(path);
    entry.insert(QStringLiteral("boundPath"), path);
    entry.insert(QStringLiteral("bound"), true);
    files[index] = entry;
    break;
  }
  if (!found) {
    setCloudMessage(QStringLiteral("当前共享配方中没有这个文件记录"), true);
    return;
  }
  bool ready = true;
  for (const QVariant& item : files) {
    if (!item.toMap().value(QStringLiteral("bound")).toBool()) {
      ready = false;
    }
  }
  cloud_import_.insert(QStringLiteral("files"), files);
  cloud_import_.insert(QStringLiteral("ready"), ready);
  emit cloudImportChanged();
  setCloudMessage(ready ? QStringLiteral("所有文件已匹配，可以导入配方")
                        : QStringLiteral("已匹配一个本机文件"), false);
}

void AppBackend::cloudImportRecipe() {
  if (cloud_import_recipe_json_.empty()) {
    setCloudMessage(QStringLiteral("请先按分享码获取共享配方"), true);
    return;
  }
  if (!cloud_import_.value(QStringLiteral("ready")).toBool()) {
    setCloudMessage(QStringLiteral("仍有配方文件未匹配本机文件，无法导入"), true);
    return;
  }
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(cloud_import_recipe_json_);
  } catch (const std::exception& error) {
    setCloudMessage(QStringLiteral("共享配方不是有效的 JSON：") + QString::fromUtf8(error.what()),
                    true);
    return;
  }
  const ft::ai::SharedRecipeBindResult bound =
      ft::ai::bind_shared_recipe_files(document, cloud_import_bindings_);
  if (!bound.ok) {
    setCloudMessage(QStringLiteral("导入配方失败：") + text(bound.error), true);
    return;
  }
  const ft::ai::RecipeOperationResult saved =
      ft::ai::save_recipe(ai_->paths(), bound.recipe);
  if (!saved.ok) {
    setCloudMessage(QStringLiteral("保存配方失败：") + text(saved.error), true);
    return;
  }
  reloadRecipes();
  loadRecipe(text(saved.recipe.id));
  resetCloudImport();
  setRecipeMessage(QStringLiteral("已从云端导入配方：") + text(saved.recipe.name), false);
  appendLog(QStringLiteral("已从云端导入配方：%1").arg(text(saved.recipe.name)));
  setCloudMessage(QStringLiteral("已导入配方：") + text(saved.recipe.name), false);
}

void AppBackend::cloudDeleteRecipe(const QString& share_code) {
  if (cloudBusy()) {
    setCloudMessage(QStringLiteral("云端请求正在处理，请稍候"), true);
    return;
  }
  const QString code = share_code.trimmed();
  if (!ft::ai::valid_share_code(bytes(code))) {
    setCloudMessage(QStringLiteral("分享码格式无效"), true);
    return;
  }
  setCloudMessage(QStringLiteral("正在删除分享 %1…").arg(code), false);
  ai_->officialClient()->deleteRecipeShare(code);
}

void AppBackend::cloudUploadDiagnostics() {
  if (cloudBusy()) {
    setCloudMessage(QStringLiteral("云端请求正在处理，请稍候"), true);
    return;
  }
  if (last_diagnostics_path_.isEmpty()) {
    setCloudMessage(QStringLiteral("还没有诊断包，请先生成诊断包"), true);
    return;
  }
  setCloudMessage(QStringLiteral("正在上传诊断包…"), false);
  ai_->officialClient()->uploadDiagnosticShare(last_diagnostics_path_);
}

void AppBackend::cloudDownloadDiagnostics(const QString& receipt_code,
                                          const QString& value) {
  if (cloudBusy()) {
    setCloudMessage(QStringLiteral("云端请求正在处理，请稍候"), true);
    return;
  }
  const QString code = receipt_code.trimmed();
  if (!ft::ai::valid_receipt_code(bytes(code))) {
    setCloudMessage(QStringLiteral("回执码格式无效，应为 dg_ 加 22 位字符"), true);
    return;
  }
  const QString destination = localPath(value);
  if (destination.isEmpty()) {
    setCloudMessage(QStringLiteral("请选择诊断包保存位置"), true);
    return;
  }
  setCloudMessage(QStringLiteral("正在按回执码获取诊断包…"), false);
  ai_->officialClient()->fetchDiagnosticShare(code, destination);
}

void AppBackend::clearCloudMessage() {
  if (cloud_message_.isEmpty() && !cloud_message_error_ &&
      cloud_last_share_code_.isEmpty()) {
    return;
  }
  cloud_message_.clear();
  cloud_message_error_ = false;
  cloud_last_share_code_.clear();
  emit cloudChanged();
}

void AppBackend::handleShareOperationFinished(const QString& operation, bool ok,
                                              const QString& error,
                                              const QVariantMap& payload) {
  if (operation == QLatin1String("upload_recipe")) {
    if (!ok) {
      setCloudMessage(QStringLiteral("分享配方失败：") + error, true);
      setRecipeMessage(QStringLiteral("分享配方失败：") + error, true);
      appendLog(QStringLiteral("云端分享配方失败：%1").arg(error));
      return;
    }
    const QString code = payload.value(QStringLiteral("shareCode")).toString();
    const QString name = payload.value(QStringLiteral("name")).toString();
    const QString expires = payload.value(QStringLiteral("expiresAt")).toString();
    cloud_last_share_code_ = code;
    emit cloudChanged();
    setCloudMessage(QStringLiteral("已分享「%1」，分享码 %2（%3 到期）")
                        .arg(name, code,
                             expires.isEmpty() ? QStringLiteral("30 天内") : expires),
                    false);
    setRecipeMessage(QStringLiteral("已分享配方，分享码：%1").arg(code), false);
    appendLog(QStringLiteral("配方已分享到云端：%1（%2）").arg(name, code));
    cloudRefreshShares();
    return;
  }
  if (operation == QLatin1String("list_recipes")) {
    if (!ok) {
      setCloudMessage(QStringLiteral("获取云端分享列表失败：") + error, true);
      return;
    }
    cloud_shares_ = payload.value(QStringLiteral("items")).toList();
    emit cloudChanged();
    return;
  }
  if (operation == QLatin1String("fetch_recipe")) {
    if (!ok) {
      resetCloudImport();
      setCloudMessage(QStringLiteral("获取共享配方失败：") + error, true);
      return;
    }
    const QString recipe_json = payload.value(QStringLiteral("recipeJson")).toString();
    const ft::ai::RecipeLoadResult parsed = ft::ai::read_shared_recipe(bytes(recipe_json));
    if (!parsed.ok) {
      resetCloudImport();
      setCloudMessage(QStringLiteral("共享配方内容无效：") + text(parsed.error), true);
      return;
    }
    const ft::ai::Recipe& recipe = parsed.recipe;
    cloud_import_recipe_json_ = bytes(recipe_json);
    cloud_import_bindings_.clear();
    QVariantMap view;
    view.insert(QStringLiteral("shareCode"),
                payload.value(QStringLiteral("shareCode")).toString());
    view.insert(QStringLiteral("name"), payload.value(QStringLiteral("name")).toString());
    view.insert(QStringLiteral("note"), text(recipe.note));
    view.insert(QStringLiteral("deviceSummary"),
                text(ft::ai::recipe_device_match_summary(recipe.device)));
    QVariantList steps;
    for (std::size_t index = 0; index < recipe.steps.size(); ++index) {
      QVariantMap item;
      item.insert(QStringLiteral("index"), static_cast<int>(index));
      item.insert(QStringLiteral("summary"),
                  text(ft::ai::recipe_step_summary(recipe.steps[index])));
      steps.append(item);
    }
    view.insert(QStringLiteral("steps"), steps);
    QVariantList files;
    bool ready = true;
    for (const ft::ai::RecipeFile& file : recipe.files) {
      QString basename = text(file.path);
      const qsizetype slash = basename.lastIndexOf(QLatin1Char('/'));
      const qsizetype backslash = basename.lastIndexOf(QLatin1Char('\\'));
      const qsizetype cut = std::max(slash, backslash);
      if (cut >= 0) {
        basename = basename.mid(cut + 1);
      }
      QVariantMap entry;
      entry.insert(QStringLiteral("sha256"), text(file.sha256));
      entry.insert(QStringLiteral("basename"), basename);
      entry.insert(QStringLiteral("bound"), false);
      entry.insert(QStringLiteral("boundPath"), QString());
      const std::filesystem::path original = platform::path_from_utf8(file.path);
      std::error_code ec;
      if (original.is_absolute() && std::filesystem::is_regular_file(original, ec)) {
        const auto fingerprint = core::fingerprint_file(original);
        if (fingerprint.ok() &&
            text(fingerprint.value().sha256).compare(text(file.sha256),
                                                     Qt::CaseInsensitive) == 0) {
          entry.insert(QStringLiteral("bound"), true);
          entry.insert(QStringLiteral("boundPath"), text(file.path));
          cloud_import_bindings_[file.sha256] = file.path;
        }
      }
      if (!entry.value(QStringLiteral("bound")).toBool()) {
        ready = false;
      }
      files.append(entry);
    }
    view.insert(QStringLiteral("files"), files);
    view.insert(QStringLiteral("ready"), ready);
    cloud_import_ = std::move(view);
    emit cloudImportChanged();
    setCloudMessage(ready ? QStringLiteral("已获取共享配方，文件均已匹配，可以导入")
                          : QStringLiteral("已获取共享配方，请为未匹配的文件选择本机文件"),
                    false);
    return;
  }
  if (operation == QLatin1String("delete_recipe")) {
    if (!ok) {
      setCloudMessage(QStringLiteral("删除配方分享失败：") + error, true);
      return;
    }
    const QString code = payload.value(QStringLiteral("shareCode")).toString();
    QVariantList filtered;
    for (const QVariant& item : cloud_shares_) {
      if (item.toMap().value(QStringLiteral("shareCode")).toString() != code) {
        filtered.append(item);
      }
    }
    cloud_shares_ = std::move(filtered);
    emit cloudChanged();
    setCloudMessage(QStringLiteral("已删除分享 %1").arg(code), false);
    appendLog(QStringLiteral("已删除云端配方分享：%1").arg(code));
    cloudRefreshShares();
    return;
  }
  if (operation == QLatin1String("upload_diagnostics")) {
    if (!ok) {
      setCloudMessage(QStringLiteral("上传诊断包失败：") + error, true);
      appendLog(QStringLiteral("上传诊断包失败：%1").arg(error));
      return;
    }
    diagnostic_receipt_ = payload;
    emit diagnosticReceiptChanged();
    const QString code = payload.value(QStringLiteral("receiptCode")).toString();
    setCloudMessage(QStringLiteral("诊断包已上传（服务器保留 7 天），回执码：%1").arg(code),
                    false);
    appendLog(QStringLiteral("诊断包已上传到云端，回执码：%1").arg(code));
    return;
  }
  if (operation == QLatin1String("fetch_diagnostics")) {
    if (!ok) {
      setCloudMessage(QStringLiteral("获取诊断包失败：") + error, true);
      return;
    }
    const QString saved = payload.value(QStringLiteral("path")).toString();
    setCloudMessage(QStringLiteral("诊断包已保存到 %1").arg(saved), false);
    appendLog(QStringLiteral("已按回执码保存诊断包：%1").arg(saved));
    return;
  }
}

void AppBackend::recomputeRecipeCheckSummary() {
  QStringList errors;
  QStringList warnings;
  if (!recipe_replay_check_.device_ok && !recipe_replay_check_.device_error.empty()) {
    errors << text(recipe_replay_check_.device_error);
  }
  for (const ft::ai::RecipeFileCheck& file : recipe_replay_check_.files) {
    if (!file.ok && !file.error.empty()) {
      errors << text(file.error);
    }
    if (!file.warning.empty()) {
      warnings << text(file.warning);
    }
  }
  recipe_replay_check_.ok = errors.isEmpty();
  recipe_replay_check_.error = bytes(errors.join(QStringLiteral("；")));
  recipe_replay_check_.warnings.clear();
  for (const QString& warning : warnings) {
    recipe_replay_check_.warnings.push_back(bytes(warning));
  }
  recipe_replay_prepared_ = recipe_replay_check_.ok;
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
}

void AppBackend::prepareRecipeReplay(const QString& id) {
  if (busy_) {
    setRecipeMessage(QStringLiteral("流光当前有操作正在进行，请稍后再校验配方"), true);
    return;
  }
  if (ai_ != nullptr && ai_->busy()) {
    setRecipeMessage(QStringLiteral("AI 助手正在回答，请等待完成或停止后再校验配方"), true);
    return;
  }
  if (recipeReplayBlocking()) {
    setRecipeMessage(QStringLiteral("配方回放进行中，不能重新校验"), true);
    return;
  }
  if (recipe_recording_) {
    setRecipeMessage(QStringLiteral("请先停止录制再回放配方"), true);
    return;
  }
  const ft::ai::RecipeLoadResult loaded =
      ft::ai::load_recipe(ai_->paths(), bytes(id.trimmed()));
  if (!loaded.ok) {
    setRecipeMessage(QStringLiteral("读取配方失败：") + text(loaded.error), true);
    return;
  }
  const ft::ai::Recipe recipe = loaded.recipe;
  const ft::ai::DeviceSnapshot snapshot = aiDeviceSnapshot();
  const QString serial = selected_serial_;

  recipe_replay_recipe_.reset();
  recipe_replay_check_ = {};
  recipe_replay_prepared_ = false;
  recipe_replay_active_ = false;
  recipe_replay_finished_ = false;
  recipe_replay_failed_ = false;
  recipe_replay_index_ = 0;
  recipe_replay_serial_.clear();
  recipe_replay_selected_paths_.assign(recipe.files.size(), std::string{});
  pending_recipe_confirm_.reset();
  recipe_replay_after_wait_.reset();
  recipe_replay_cancel_.reset();
  recipe_replay_cancel_requested_ = false;
  recipe_replay_wait_in_flight_ = false;
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  setRecipeMessage(QStringLiteral("正在校验机型匹配与文件…"), false);

  const std::vector<std::string> selected_paths = recipe_replay_selected_paths_;
  runAsync<ft::ai::RecipePlaybackCheck>(
      QStringLiteral("正在校验配方…"),
      [recipe, snapshot, selected_paths] {
        return ft::ai::check_recipe_playback(recipe, snapshot, true, selected_paths);
      },
      [this, recipe, snapshot, serial](ft::ai::RecipePlaybackCheck check) {
        recipe_replay_recipe_ = recipe;
        recipe_replay_check_ = std::move(check);
        recipe_replay_snapshot_ = snapshot;
        recipe_replay_serial_ = serial;
        recipe_replay_prepared_ = recipe_replay_check_.ok;
        recipe_replay_active_ = false;
        recipe_replay_finished_ = !recipe_replay_check_.ok;
        recipe_replay_failed_ = !recipe_replay_check_.ok;
        recipe_replay_index_ = 0;
        recipe_replay_ = recipeReplayState();
        emit recipeReplayChanged();
        const bool has_warnings = !recipe_replay_check_.warnings.empty();
        if (has_warnings) {
          QStringList warning_list;
          for (const std::string& warning : recipe_replay_check_.warnings) {
            warning_list << text(warning);
          }
          const QString warning_message =
              QStringLiteral("%1 个文件与配方记录的 SHA-256 不一致，将按当前文件继续")
                  .arg(warning_list.size());
          toastWarning(QStringLiteral("配方文件 SHA-256 不一致"), warning_message);
          appendLog(QStringLiteral("Warning: 配方校验：") +
                    warning_list.join(QStringLiteral("；")));
        }
        if (recipe_replay_prepared_) {
          const QString message =
              has_warnings
                  ? QStringLiteral("配方校验通过（有 SHA-256 警告，可按当前文件继续回放）")
                  : QStringLiteral("配方校验通过，可以开始回放");
          setRecipeMessage(message, false);
          appendLog(QStringLiteral("配方校验通过：%1").arg(text(recipe.name)));
          notifications_->succeed(
              QString(), QStringLiteral("配方校验通过"),
              has_warnings ? QStringLiteral("机型匹配；部分文件 SHA-256 与配方记录不一致，仅警告")
                           : QStringLiteral("机型匹配与文件 SHA-256 校验通过"));
        } else {
          setRecipeMessage(QStringLiteral("配方校验失败：") +
                               text(recipe_replay_check_.error),
                           true);
          appendLog(QStringLiteral("配方校验失败：%1（%2）")
                        .arg(text(recipe.name), text(recipe_replay_check_.error)));
          notifications_->fail(QString(), QStringLiteral("配方校验失败"),
                               text(recipe_replay_check_.error));
        }
      },
      [this] { setRecipeMessage(QStringLiteral("校验配方时发生内部错误"), true); });
}

QVariantMap AppBackend::recipeConfirmationRequest(const QString& request_id) const {
  QVariantMap request;
  request.insert(QStringLiteral("id"), request_id);
  if (!recipe_replay_recipe_.has_value()) {
    return request;
  }
  const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
  const QVariantMap device = recipeReplayDeviceMap();
  const bool high_risk = ft::ai::recipe_has_high_risk(recipe);
  request.insert(QStringLiteral("title"),
                 QStringLiteral("确认开始配方回放：%1").arg(text(recipe.name)));
  request.insert(QStringLiteral("device"), device);

  QVariantList fields;
  const auto add_field = [&fields](const QString& label, const QString& value) {
    QVariantMap row;
    row.insert(QStringLiteral("label"), label);
    row.insert(QStringLiteral("value"),
               value.isEmpty() ? QStringLiteral("—") : value);
    fields.append(row);
  };
  const QString serial = device.value(QStringLiteral("serial")).toString();
  const QString model = device.value(QStringLiteral("model")).toString();
  const QString codename = device.value(QStringLiteral("codename")).toString();
  QString model_text = model;
  if (!codename.isEmpty() && codename != QStringLiteral("—") &&
      codename != QStringLiteral("读取中")) {
    if (!model_text.isEmpty() && model_text != QStringLiteral("—") &&
        model_text != QStringLiteral("读取中")) {
      model_text += QStringLiteral(" · ");
    }
    model_text += codename;
  }
  add_field(QStringLiteral("设备"), serial);
  add_field(QStringLiteral("机型"), model_text);
  add_field(QStringLiteral("槽位"), device.value(QStringLiteral("slot")).toString());
  add_field(QStringLiteral("模式"), device.value(QStringLiteral("state")).toString());
  add_field(QStringLiteral("步骤"), QStringLiteral("%1 步").arg(recipe.steps.size()));
  add_field(QStringLiteral("文件"), QStringLiteral("%1 个").arg(recipe.files.size()));
  add_field(QStringLiteral("风险等级"), high_risk ? QStringLiteral("高") : QStringLiteral("中"));
  request.insert(QStringLiteral("fields"), fields);

  QVariantList steps;
  for (std::size_t index = 0; index < recipe.steps.size(); ++index) {
    const ft::ai::RecipeStep& step = recipe.steps[index];
    QVariantMap item;
    item.insert(QStringLiteral("index"), static_cast<int>(index));
    item.insert(QStringLiteral("summary"), text(ft::ai::recipe_step_summary(step)));
    item.insert(QStringLiteral("riskLevel"),
                ft::ai::recipe_step_is_high_risk(step) ? QStringLiteral("高")
                                                       : QStringLiteral("中"));
    item.insert(QStringLiteral("risk"), recipe_step_risk_note(step));
    steps.append(item);
  }
  request.insert(QStringLiteral("steps"), steps);

  QVariantList files;
  for (const ft::ai::RecipeFileCheck& file : recipe_replay_check_.files) {
    QVariantMap item;
    item.insert(QStringLiteral("recipePath"), text(file.recipe_path));
    item.insert(QStringLiteral("path"), text(file.path));
    item.insert(QStringLiteral("expectedSha256"), text(file.expected_sha256));
    item.insert(QStringLiteral("actualSha256"), text(file.actual_sha256));
    item.insert(QStringLiteral("matched"), file.matched);
    item.insert(QStringLiteral("overridden"), file.overridden);
    item.insert(QStringLiteral("warning"), text(file.warning));
    item.insert(QStringLiteral("error"), text(file.error));
    files.append(item);
  }
  request.insert(QStringLiteral("files"), files);

  QVariantList warnings;
  for (const std::string& warning : recipe_replay_check_.warnings) {
    warnings.append(text(warning));
  }
  request.insert(QStringLiteral("warnings"), warnings);
  request.insert(QStringLiteral("riskLevel"),
                 high_risk ? QStringLiteral("高") : QStringLiteral("中"));
  request.insert(
      QStringLiteral("risk"),
      high_risk
          ? QStringLiteral("高风险：回放包含刷入或擦除步骤，可能覆盖分区或导致设备无法启动；"
                           "请确认设备、机型、槽位、步骤与文件内容")
          : QStringLiteral("中风险：回放包含备份或重启步骤，会读取分区或中断连接；"
                           "请确认设备与步骤"));
  request.insert(
      QStringLiteral("note"),
      high_risk ? QStringLiteral("回放开始前只确认这一次；开始后自动执行，并按 serial "
                                 "等待设备模式就绪；任意步骤失败会立即停止")
                : QStringLiteral("回放开始前只确认这一次；开始后自动执行，并按 serial "
                                 "等待设备模式就绪"));
  return request;
}

void AppBackend::startRecipeReplay() {
  if (busy_) {
    setRecipeMessage(QStringLiteral("流光当前有操作正在进行，请稍后再开始回放"), true);
    return;
  }
  if (ai_ != nullptr && ai_->busy()) {
    setRecipeMessage(QStringLiteral("AI 助手正在回答，请等待完成或停止后再开始回放"), true);
    return;
  }
  if (recipeReplayBlocking()) {
    return;
  }
  if (!recipe_replay_recipe_.has_value() || !recipe_replay_prepared_ ||
      !recipe_replay_check_.ok) {
    setRecipeMessage(QStringLiteral("请先校验配方并确认机型匹配、文件可读"), true);
    return;
  }
  if (recipe_recording_) {
    setRecipeMessage(QStringLiteral("请先停止录制再回放配方"), true);
    return;
  }
  if (selected_serial_ != recipe_replay_serial_) {
    const QString message = QStringLiteral("当前设备 serial 已变化，配方回放未开始");
    recipe_replay_check_.ok = false;
    recipe_replay_check_.error = bytes(message);
    recipe_replay_prepared_ = false;
    recipe_replay_finished_ = true;
    recipe_replay_failed_ = true;
    recipe_replay_ = recipeReplayState();
    emit recipeReplayChanged();
    setRecipeMessage(message, true);
    return;
  }
  const QString request_id = QString::fromLatin1(
      QByteArray::number(QRandomGenerator::system()->generate64(), 16));
  PendingRecipeConfirmation pending;
  pending.id = request_id;
  pending.serial = recipe_replay_serial_;
  pending_recipe_confirm_ = pending;
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  setRecipeMessage(QStringLiteral("等待确认开始配方回放"), false);
  appendLog(QStringLiteral("配方回放等待确认：%1（%2 步）")
                .arg(text(recipe_replay_recipe_->name))
                .arg(recipe_replay_recipe_->steps.size()));
  emit recipeConfirmationRequested(recipeConfirmationRequest(request_id));
}

bool AppBackend::confirmRecipeReplay(const QString& request_id) {
  if (!pending_recipe_confirm_.has_value() || pending_recipe_confirm_->id != request_id) {
    setRecipeMessage(QStringLiteral("配方确认请求已失效"), true);
    return false;
  }
  if (busy_) {
    setRecipeMessage(QStringLiteral("流光当前有操作正在进行，请稍后再确认"), true);
    return false;
  }
  const PendingRecipeConfirmation pending = *pending_recipe_confirm_;
  if (pending.serial != selected_serial_) {
    const QString message = QStringLiteral("设备 serial 已变化，配方回放未开始");
    pending_recipe_confirm_.reset();
    recipe_replay_check_.ok = false;
    recipe_replay_check_.error = bytes(message);
    recipe_replay_prepared_ = false;
    recipe_replay_active_ = false;
    recipe_replay_finished_ = true;
    recipe_replay_failed_ = true;
    recipe_replay_ = recipeReplayState();
    emit recipeReplayChanged();
    emit recipeConfirmationDismissed();
    setRecipeMessage(message, true);
    appendLog(QStringLiteral("Warning: ") + message);
    notifications_->fail(QString(), QStringLiteral("配方回放未开始"), message);
    return false;
  }
  pending_recipe_confirm_.reset();
  recipe_replay_active_ = true;
  recipe_replay_finished_ = false;
  recipe_replay_failed_ = false;
  recipe_replay_index_ = 0;
  recipe_replay_cancel_requested_ = false;
  recipe_replay_cancel_ = std::make_shared<std::atomic<bool>>(false);
  recipe_replay_after_wait_.reset();
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  appendLog(QStringLiteral("配方回放开始：%1")
                .arg(text(recipe_replay_recipe_->name)));
  notifications_->start(QStringLiteral("recipe-replay"), recipeReplayNotificationTitle(),
                        QStringLiteral("准备回放"), recipeReplayNotificationProgress());
  startRecipeReplayStep();
  return true;
}

void AppBackend::cancelRecipeReplayConfirmation(const QString& request_id) {
  if (!pending_recipe_confirm_.has_value() ||
      pending_recipe_confirm_->id != request_id) {
    return;
  }
  pending_recipe_confirm_.reset();
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  emit recipeConfirmationDismissed();
  setRecipeMessage(QStringLiteral("已取消配方回放"), false);
  appendLog(QStringLiteral("配方回放确认已取消"));
  notifications_->inform(QStringLiteral("recipe-replay"), QStringLiteral("已取消配方回放"),
                         QString());
}

void AppBackend::finishRecipeReplay(bool success, const QString& message) {
  pending_recipe_confirm_.reset();
  recipe_replay_after_wait_.reset();
  recipe_replay_active_ = false;
  recipe_replay_prepared_ = false;
  recipe_replay_finished_ = true;
  recipe_replay_failed_ = !success;
  recipe_replay_wait_in_flight_ = false;
  recipe_replay_cancel_requested_ = false;
  recipe_replay_cancel_.reset();
  if (success) {
    recipe_replay_check_.error.clear();
  } else {
    recipe_replay_check_.error = bytes(message);
  }
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  setRecipeMessage(message, !success);
  if (success) {
    appendCompletionLog(QStringLiteral("配方回放完成"), message,
                        QStringLiteral("success"));
  } else {
    appendLog(QStringLiteral("Error: 配方回放失败：%1").arg(message));
    notifications_->fail(QStringLiteral("recipe-replay"), QStringLiteral("配方回放失败"),
                         message);
  }
  scheduleDetailsRefresh();
}

void AppBackend::cancelRecipeReplayInternal() {
  pending_recipe_confirm_.reset();
  recipe_replay_after_wait_.reset();
  recipe_replay_active_ = false;
  recipe_replay_prepared_ = false;
  recipe_replay_finished_ = true;
  recipe_replay_failed_ = false;
  recipe_replay_wait_in_flight_ = false;
  recipe_replay_cancel_requested_ = false;
  recipe_replay_cancel_.reset();
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  setRecipeMessage(QStringLiteral("已取消配方回放"), false);
  appendLog(QStringLiteral("配方回放已取消"));
  notifications_->inform(QStringLiteral("recipe-replay"), QStringLiteral("已取消配方回放"),
                         QString());
  scheduleDetailsRefresh();
}

void AppBackend::cancelRecipeReplay() {
  if (pending_recipe_confirm_.has_value()) {
    pending_recipe_confirm_.reset();
    emit recipeConfirmationDismissed();
    recipe_replay_ = recipeReplayState();
    emit recipeReplayChanged();
    setRecipeMessage(QStringLiteral("已取消配方回放"), false);
    appendLog(QStringLiteral("配方回放确认已取消"));
    notifications_->inform(QStringLiteral("recipe-replay"), QStringLiteral("已取消配方回放"),
                           QString());
    return;
  }
  if (!recipe_replay_active_ && !recipe_replay_prepared_) {
    return;
  }
  if (recipe_replay_active_) {
    recipe_replay_cancel_requested_ = true;
    if (recipe_replay_cancel_) {
      recipe_replay_cancel_->store(true);
    }
    if (busy_) {
      setRecipeMessage(QStringLiteral("正在取消配方回放，当前步骤完成后停止…"), false);
      return;
    }
    cancelRecipeReplayInternal();
    return;
  }
  recipe_replay_prepared_ = false;
  recipe_replay_finished_ = true;
  recipe_replay_failed_ = false;
  recipe_replay_ = recipeReplayState();
  emit recipeReplayChanged();
  setRecipeMessage(QStringLiteral("已取消配方回放"), false);
  appendLog(QStringLiteral("配方回放已取消"));
  notifications_->inform(QStringLiteral("recipe-replay"), QStringLiteral("已取消配方回放"),
                         QString());
}

void AppBackend::selectRecipeReplayFile(int index, const QString& path) {
  if (busy_) {
    setRecipeMessage(QStringLiteral("流光当前有操作正在进行，请稍后再选择文件"), true);
    return;
  }
  if (recipeReplayBlocking()) {
    setRecipeMessage(QStringLiteral("配方回放进行中，不能更换文件"), true);
    return;
  }
  if (!recipe_replay_recipe_.has_value()) {
    setRecipeMessage(QStringLiteral("请先选择并校验配方"), true);
    return;
  }
  const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
  if (index < 0 || index >= static_cast<int>(recipe.files.size())) {
    setRecipeMessage(QStringLiteral("配方文件序号无效"), true);
    return;
  }
  const QString clean_path = localPath(path).trimmed();
  if (clean_path.isEmpty()) {
    setRecipeMessage(QStringLiteral("请选择要使用的本地文件"), true);
    return;
  }
  if (recipe_replay_selected_paths_.size() != recipe.files.size()) {
    recipe_replay_selected_paths_.assign(recipe.files.size(), std::string{});
  }
  std::vector<std::string> selected = recipe_replay_selected_paths_;
  const std::size_t file_index = static_cast<std::size_t>(index);
  selected[file_index] = bytes(clean_path);
  setRecipeMessage(QStringLiteral("正在检查所选文件…"), false);
  runAsync<ft::ai::RecipeFileCheck>(
      QStringLiteral("正在检查所选文件…"),
      [recipe, selected, file_index] {
        return ft::ai::check_recipe_file(recipe.files[file_index], selected[file_index]);
      },
      [this, recipe, selected, file_index, clean_path](ft::ai::RecipeFileCheck file_check) {
        recipe_replay_selected_paths_ = selected;
        if (recipe_replay_check_.files.size() != recipe.files.size()) {
          recipe_replay_check_.files.resize(recipe.files.size());
          for (std::size_t i = 0; i < recipe.files.size(); ++i) {
            if (recipe_replay_check_.files[i].recipe_path.empty()) {
              recipe_replay_check_.files[i].recipe_path = recipe.files[i].path;
              recipe_replay_check_.files[i].path = recipe.files[i].path;
              recipe_replay_check_.files[i].expected_sha256 = recipe.files[i].sha256;
            }
          }
        }
        recipe_replay_check_.files[file_index] = std::move(file_check);
        recomputeRecipeCheckSummary();
        const ft::ai::RecipeFileCheck& checked = recipe_replay_check_.files[file_index];
        if (checked.ok) {
          if (!checked.matched) {
            const QString message =
                QStringLiteral("文件 %1 的 SHA-256 与配方记录不一致，将按当前文件继续")
                    .arg(clean_path);
            toastWarning(QStringLiteral("文件 SHA-256 与配方不一致"), message);
            appendLog(QStringLiteral("Warning: ") + message);
            setRecipeMessage(
                QStringLiteral("已选择文件，但 SHA-256 与配方记录不一致（仅警告，可继续回放）"),
                false);
          } else {
            setRecipeMessage(QStringLiteral("已选择与配方 SHA-256 一致的文件"), false);
          }
        } else {
          const QString message =
              QStringLiteral("所选文件不可用：%1").arg(text(checked.error));
          setRecipeMessage(message, true);
          appendLog(QStringLiteral("Warning: ") + message);
          toasts_->error(QStringLiteral("配方文件不可用"), message);
        }
        const bool ready = recipe_replay_check_.ok;
        recipe_replay_prepared_ = ready;
        recipe_replay_finished_ = !ready;
        recipe_replay_failed_ = !ready;
        recipe_replay_ = recipeReplayState();
        emit recipeReplayChanged();
      },
      [this] { setRecipeMessage(QStringLiteral("检查所选文件时发生内部错误"), true); });
}

void AppBackend::startRecipeReplayStep() {
  if (!recipe_replay_recipe_.has_value()) {
    return;
  }
  if (recipe_replay_cancel_requested_ ||
      (recipe_replay_cancel_ && recipe_replay_cancel_->load())) {
    cancelRecipeReplayInternal();
    return;
  }
  const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
  if (recipe_replay_index_ >= static_cast<int>(recipe.steps.size())) {
    finishRecipeReplay(true, QStringLiteral("配方回放完成，共 %1 步").arg(recipe.steps.size()));
    return;
  }
  if (selected_serial_ != recipe_replay_serial_) {
    finishRecipeReplay(false,
                       QStringLiteral("设备 serial 已变化或已切换，配方回放已停止"));
    return;
  }
  if (demo_) {
    executeRecipeStep();
    return;
  }
  waitForRecipeStepReady();
}

void AppBackend::waitForRecipeStepReady() {
  if (!recipe_replay_recipe_.has_value()) {
    return;
  }
  const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
  if (recipe_replay_index_ < 0 ||
      recipe_replay_index_ >= static_cast<int>(recipe.steps.size())) {
    finishRecipeReplay(true, QStringLiteral("配方回放完成"));
    return;
  }
  if (!recipe_replay_cancel_) {
    recipe_replay_cancel_ = std::make_shared<std::atomic<bool>>(false);
  }
  const std::shared_ptr<std::atomic<bool>> cancel_flag = recipe_replay_cancel_;
  const int step_index = recipe_replay_index_;
  const ft::ai::RecipeStep& step = recipe.steps[static_cast<std::size_t>(step_index)];
  const ft::ai::RecipeStepModeRequirement requirement =
      ft::ai::recipe_step_mode_requirement(step);
  const bool check_files = step_index == 0;
  const std::optional<ReplayAfterWait> after = recipe_replay_after_wait_;
  const QString serial_text = recipe_replay_serial_;
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto timeout = wait_env_ms("LIUGUANG_REPLAY_WAIT_TIMEOUT_MS", 90000, 100);
  const auto poll_interval = wait_env_ms("LIUGUANG_REPLAY_POLL_MS", 300, 100);
  const std::vector<std::string> selected_paths = recipe_replay_selected_paths_;
  recipe_replay_wait_in_flight_ = true;

  runAsync<ReplayStepReadyOutcome>(
      QStringLiteral("正在等待设备就绪（第 %1 步）…").arg(step_index + 1),
      [recipe, requirement, check_files, after, serial_text, tools, observe, timeout,
       poll_interval, selected_paths, cancel_flag] {
        ReplayStepReadyOutcome outcome;
        const auto is_cancelled = [cancel_flag] {
          return cancel_flag && cancel_flag->load();
        };
        if (is_cancelled()) {
          outcome.cancelled = true;
          return outcome;
        }
        if (check_files) {
          outcome.files_checked = true;
          outcome.files = ft::ai::check_recipe_files(recipe, selected_paths);
          outcome.files_ok = outcome.files.ok;
          if (!outcome.files_ok) {
            outcome.files_error = outcome.files.error;
            return outcome;
          }
        }
        const auto run_wait = [&](services::DeviceWaitMode wait_mode, bool auto_enter,
                                  bool require_leave, std::string previous) {
          services::ModeWaitOptions options;
          options.wait.tools = tools;
          options.wait.process = observe;
          options.wait.timeout = timeout;
          options.wait.poll_interval = poll_interval;
          options.auto_enter_fastboot = auto_enter;
          options.require_leave = require_leave;
          options.previous_state_token = std::move(previous);
          options.cancelled = is_cancelled;
          services::DeviceService service;
          return service.wait_for_mode(bytes(serial_text), wait_mode, options);
        };
        if (after.has_value()) {
          auto after_result =
              run_wait(after->mode, false, after->require_leave,
                       after->previous_state_token);
          if (!after_result.ok()) {
            outcome.wait_error = after_result.error();
            outcome.cancelled = is_cancelled() ||
                                after_result.error().code == core::ErrorCode::Cancelled;
            return outcome;
          }
          outcome.wait = after_result.value();
          outcome.wait_ok = true;
          if (!outcome.wait.reached || outcome.wait.serial_changed ||
              outcome.wait.timed_out) {
            return outcome;
          }
        }
        services::DeviceWaitMode step_mode = services::DeviceWaitMode::Any;
        bool auto_enter = false;
        switch (requirement) {
          case ft::ai::RecipeStepModeRequirement::Fastboot:
            step_mode = services::DeviceWaitMode::Fastboot;
            auto_enter = true;
            break;
          case ft::ai::RecipeStepModeRequirement::Adb:
            step_mode = services::DeviceWaitMode::Adb;
            break;
          case ft::ai::RecipeStepModeRequirement::Any:
            step_mode = services::DeviceWaitMode::Any;
            break;
        }
        auto step_result = run_wait(step_mode, auto_enter, false, {});
        if (!step_result.ok()) {
          outcome.wait_error = step_result.error();
          outcome.cancelled = is_cancelled() ||
                              step_result.error().code == core::ErrorCode::Cancelled;
          return outcome;
        }
        outcome.wait = step_result.value();
        outcome.wait_ok = true;
        return outcome;
      },
      [this, step_index, serial_text, after](ReplayStepReadyOutcome outcome) {
        recipe_replay_wait_in_flight_ = false;
        if (recipe_replay_cancel_requested_ ||
            (recipe_replay_cancel_ && recipe_replay_cancel_->load()) ||
            outcome.cancelled) {
          cancelRecipeReplayInternal();
          return;
        }
        if (outcome.files_checked) {
          const std::vector<ft::ai::RecipeFileCheck> previous_files =
              recipe_replay_check_.files;
          recipe_replay_check_.files = outcome.files.files;
          if (!outcome.files_ok) {
            recomputeRecipeCheckSummary();
            const core::Error error{
                core::ErrorCode::IoError,
                outcome.files_error.empty() ? std::string("recipe file is missing")
                                            : outcome.files_error,
                "重新选择配方文件后再开始回放", {}};
            emitFailure(QStringLiteral("配方回放未开始"), error, true);
            finishRecipeReplay(false,
                               QStringLiteral("配方回放未开始：") + text(error.message));
            return;
          }
          QStringList changed;
          for (std::size_t i = 0; i < outcome.files.files.size(); ++i) {
            const ft::ai::RecipeFileCheck& current = outcome.files.files[i];
            const ft::ai::RecipeFileCheck* previous =
                i < previous_files.size() ? &previous_files[i] : nullptr;
            if (current.ok && !current.matched &&
                (previous == nullptr || previous->actual_sha256 != current.actual_sha256 ||
                 previous->matched || previous->warning.empty())) {
              changed << text(current.path);
            }
          }
          recomputeRecipeCheckSummary();
          if (!changed.isEmpty()) {
            const QString message =
                QStringLiteral("%1 个文件与配方记录的 SHA-256 不一致，将按当前文件继续")
                    .arg(changed.size());
            toastWarning(QStringLiteral("配方文件 SHA-256 已变化"), message);
            appendLog(QStringLiteral("Warning: 配方回放前文件 SHA-256 与配方记录不一致：") +
                      changed.join(QStringLiteral("，")));
          }
        }
        if (!outcome.wait_ok || !outcome.wait.reached) {
          if (outcome.wait.serial_changed) {
            const QString message =
                QStringLiteral("设备 serial 已变化（检测到 %1，目标 %2），配方回放已停止")
                    .arg(text(outcome.wait.changed_serial), serial_text);
            appendLog(QStringLiteral("Warning: ") + message);
            finishRecipeReplay(false, message);
            return;
          }
          if (outcome.wait.timed_out) {
            const QString message =
                QStringLiteral("等待设备 %1 就绪超时（未找到设备），配方回放已停止")
                    .arg(serial_text);
            appendLog(QStringLiteral("Warning: ") + message);
            finishRecipeReplay(false, message);
            return;
          }
          const core::Error error =
              outcome.wait_error.message.empty()
                  ? core::Error{core::ErrorCode::Internal,
                                "waiting for the device mode failed",
                                "reconnect the device and retry", {}}
                  : outcome.wait_error;
          emitFailure(QStringLiteral("配方回放失败"), error, true);
          finishRecipeReplay(false,
                             QStringLiteral("配方回放失败：") + error_text(error));
          return;
        }
        if (!outcome.wait.devices.empty()) {
          adoptLiveDevices(outcome.wait.devices, outcome.wait.warnings, false);
        }
        if (selected_serial_ != serial_text) {
          finishRecipeReplay(false,
                             QStringLiteral("设备 serial 已变化或已切换，配方回放已停止"));
          return;
        }
        recipe_replay_after_wait_.reset();
        recipe_replay_snapshot_ = aiDeviceSnapshot();
        recipe_replay_ = recipeReplayState();
        emit recipeReplayChanged();
        executeRecipeStep();
      },
      [this] {
        recipe_replay_wait_in_flight_ = false;
        finishRecipeReplay(false, QStringLiteral("等待设备就绪时发生内部错误"));
      });
}

void AppBackend::executeRecipeStep() {
  if (!recipe_replay_recipe_.has_value()) {
    return;
  }
  const ft::ai::Recipe& recipe = *recipe_replay_recipe_;
  if (recipe_replay_index_ < 0 ||
      recipe_replay_index_ >= static_cast<int>(recipe.steps.size())) {
    finishRecipeReplay(true, QStringLiteral("配方回放完成"));
    return;
  }
  if (selected_serial_ != recipe_replay_serial_) {
    finishRecipeReplay(false,
                       QStringLiteral("设备 serial 已变化或已切换，配方回放已停止"));
    return;
  }
  const ft::ai::RecipeStep& step = recipe.steps[static_cast<std::size_t>(recipe_replay_index_)];
  const QString tool = text(step.tool);
  const QString note = QStringLiteral("配方回放：") + text(recipe.name);
  const int one_based_index = recipe_replay_index_ + 1;
  const std::string serial = bytes(recipe_replay_serial_);
  const auto tools = tools_;
  const auto processes = operationProcesses();
  recipe_replay_snapshot_ = aiDeviceSnapshot();
  const ft::ai::DeviceSnapshot snapshot = recipe_replay_snapshot_;

  const auto cancel_requested = [this] {
    return recipe_replay_cancel_requested_ ||
           (recipe_replay_cancel_ && recipe_replay_cancel_->load());
  };
  const auto advance = [this] {
    if (recipe_replay_cancel_requested_ ||
        (recipe_replay_cancel_ && recipe_replay_cancel_->load())) {
      cancelRecipeReplayInternal();
      return;
    }
    ++recipe_replay_index_;
    recipe_replay_ = recipeReplayState();
    emit recipeReplayChanged();
    setRecipeMessage(QStringLiteral("第 %1 步已完成，继续下一步…")
                         .arg(recipe_replay_index_),
                     false);
    startRecipeReplayStep();
  };
  const auto fail_with = [this](const core::Error& error, const QString& title) {
    emitFailure(title, error, true);
    finishRecipeReplay(false, title + QStringLiteral("：") + error_text(error));
  };

  if (demo_) {
    const QString label = text(ft::ai::recipe_step_summary(step));
    runDemoAsync(QStringLiteral("正在回放配方：%1…").arg(label), 600,
                 [this, advance, label] {
                   appendLog(QStringLiteral("配方回放步骤（演示）完成：%1").arg(label));
                   advance();
                 });
    return;
  }

  if (tool == QStringLiteral("liuguang_flash")) {
    const QString partition = text(step.arguments.value("partition", std::string()));
    const QString recorded_image = text(step.arguments.value("image", std::string()));
    const auto normalize_path = [](const std::string& value) {
      return std::filesystem::path(value).lexically_normal().string();
    };
    int file_index = -1;
    for (std::size_t index = 0; index < recipe_replay_check_.files.size(); ++index) {
      if (normalize_path(recipe_replay_check_.files[index].recipe_path) ==
          normalize_path(bytes(recorded_image))) {
        file_index = static_cast<int>(index);
        break;
      }
    }
    if (file_index < 0) {
      const core::Error error{core::ErrorCode::IoError,
                              "配方镜像文件校验信息缺失",
                              "rerun recipe validation before playback", {}};
      recordAction(snapshot, QStringLiteral("flash"),
                   nlohmann::json{{"partition", bytes(partition)},
                                  {"image", bytes(recorded_image)}},
                   false, error_text(error), recorded_image, {}, note, false);
      fail_with(error, QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
      return;
    }
    const ft::ai::RecipeFileCheck checked =
        recipe_replay_check_.files[static_cast<std::size_t>(file_index)];
    const QString image = checked.path.empty() ? recorded_image : text(checked.path);
    const QString recipe_sha = text(checked.expected_sha256);
    const std::filesystem::path image_path = platform::path_from_utf8(bytes(image));
    const std::string partition_bytes = bytes(partition);
    const std::string image_bytes = bytes(image);
    struct ReplayFlashOutcome {
      core::Result<void> result;
      std::string phase = "file";
      core::FileFingerprint actual;
      bool mismatch = false;
      std::string initial_sha;
    };
    const nlohmann::json parameters = {{"partition", partition_bytes},
                                      {"image", image_bytes}};
    runAsync<ReplayFlashOutcome>(
        QStringLiteral("正在回放配方：刷入 %1…").arg(partition),
        [tools, processes, serial, partition_bytes, image_path, recipe_sha] {
          ReplayFlashOutcome outcome;
          const auto fingerprint = core::fingerprint_file(image_path);
          if (!fingerprint.ok()) {
            outcome.phase = "file";
            outcome.result = core::Result<void>{fingerprint.error()};
            return outcome;
          }
          core::FileFingerprint expected = fingerprint.value();
          outcome.actual = expected;
          outcome.initial_sha = expected.sha256;
          outcome.mismatch = expected.sha256 != recipe_sha;
          services::FlashService service;
          services::FlashRequest request;
          request.serial = serial;
          request.partition = partition_bytes;
          request.image = image_path;
          request.confirmed = true;
          outcome.phase = "flash";
          for (int attempt = 0; attempt < 3; ++attempt) {
            request.confirmation_token =
                services::flash_confirmation_token(serial, partition_bytes, expected);
            auto result = service.flash(request, tools, processes);
            if (result.ok()) {
              outcome.actual = expected;
              outcome.result = core::Result<void>{};
              return outcome;
            }
            if (result.error().code != core::ErrorCode::SafetyRefused) {
              outcome.result = result;
              return outcome;
            }
            const auto fresh = core::fingerprint_file(image_path);
            if (!fresh.ok()) {
              outcome.result = result;
              return outcome;
            }
            if (fresh.value().sha256 == expected.sha256 &&
                fresh.value().size == expected.size) {
              outcome.result = result;
              return outcome;
            }
            expected = fresh.value();
            outcome.actual = expected;
            outcome.mismatch = expected.sha256 != recipe_sha;
          }
          outcome.result = core::Result<void>{core::Error{
              core::ErrorCode::SafetyRefused,
              "recipe image kept changing while flashing",
              "stop modifying the image file and retry the recipe", {}}};
          return outcome;
        },
        [this, advance, fail_with, cancel_requested, file_index, image, partition,
         recipe_sha, parameters, note, one_based_index, snapshot](ReplayFlashOutcome outcome) {
          const QString actual_sha = text(outcome.actual.sha256);
          const bool mismatch = outcome.mismatch;
          if (!outcome.result.ok()) {
            if (file_index >= 0 &&
                static_cast<std::size_t>(file_index) < recipe_replay_check_.files.size() &&
                outcome.phase == "file") {
              ft::ai::RecipeFileCheck& file =
                  recipe_replay_check_.files[static_cast<std::size_t>(file_index)];
              file.ok = false;
              file.matched = false;
              file.error = outcome.result.error().message;
              file.warning.clear();
              recomputeRecipeCheckSummary();
            }
            recordAction(snapshot, QStringLiteral("flash"), parameters, false,
                         error_text(outcome.result.error()), image, actual_sha, note, false);
            fail_with(outcome.result.error(),
                      QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
            return;
          }
          if (file_index >= 0 &&
              static_cast<std::size_t>(file_index) < recipe_replay_check_.files.size()) {
            ft::ai::RecipeFileCheck& file =
                recipe_replay_check_.files[static_cast<std::size_t>(file_index)];
            const bool prior_match = file.matched;
            const std::string prior_actual = file.actual_sha256;
            file.ok = true;
            file.path = bytes(image);
            file.actual_sha256 = outcome.actual.sha256;
            file.size = outcome.actual.size;
            file.matched = !mismatch;
            file.error.clear();
            if (mismatch) {
              file.warning = "SHA-256 与配方记录不一致，已按当前文件继续";
              if (prior_match || prior_actual != outcome.actual.sha256) {
                toastWarning(
                    QStringLiteral("配方文件 SHA-256 不一致"),
                    QStringLiteral("文件 %1 与配方记录的 SHA-256 不一致，已按当前文件继续")
                        .arg(image));
              }
              appendLog(QStringLiteral("Warning: 配方回放刷入使用与配方记录 SHA-256 不一致的文件：%1（配方 %2，实际 %3）")
                            .arg(image, recipe_sha, actual_sha));
            } else {
              file.warning.clear();
            }
            recomputeRecipeCheckSummary();
          }
          recordAction(snapshot, QStringLiteral("flash"), parameters, true, {}, image,
                       actual_sha, note, false);
          appendLog(QStringLiteral("配方回放步骤完成：刷入 %1").arg(partition));
          if (cancel_requested()) {
            cancelRecipeReplayInternal();
            return;
          }
          advance();
        },
        [this, advance, fail_with, parameters, note, image, one_based_index, snapshot] {
          const core::Error error{core::ErrorCode::Internal,
                                  "配方回放步骤在后台执行失败",
                                  "retry the recipe; the failed step is recorded locally",
                                  {}};
          recordAction(snapshot, QStringLiteral("flash"), parameters, false,
                       error_text(error), image, {}, note, false);
          fail_with(error,
                    QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_erase")) {
    const QString partition = text(step.arguments.value("partition", std::string()));
    const nlohmann::json parameters = {{"partition", bytes(partition)}};
    runAsync<core::Result<void>>(
        QStringLiteral("正在回放配方：擦除 %1…").arg(partition),
        [tools, processes, serial, partition_bytes = bytes(partition)] {
          services::FlashService service;
          services::EraseRequest request;
          request.serial = serial;
          request.partition = partition_bytes;
          request.confirmed = true;
          request.confirmation_token =
              services::erase_confirmation_token(serial, partition_bytes);
          return service.erase(request, tools, processes);
        },
        [this, advance, fail_with, cancel_requested, parameters, note, one_based_index,
         snapshot](core::Result<void> result) {
          if (!result.ok()) {
            recordAction(snapshot, QStringLiteral("erase"), parameters, false,
                         error_text(result.error()), {}, {}, note, false);
            fail_with(result.error(),
                      QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
            return;
          }
          recordAction(snapshot, QStringLiteral("erase"), parameters, true, {}, {}, {},
                       note, false);
          appendLog(QStringLiteral("配方回放步骤完成：擦除 %1")
                        .arg(text(parameters.value("partition", std::string()))));
          if (cancel_requested()) {
            cancelRecipeReplayInternal();
            return;
          }
          advance();
        },
        [this, advance, fail_with, parameters, note, one_based_index, snapshot] {
          const core::Error error{core::ErrorCode::Internal,
                                  "配方回放步骤在后台执行失败",
                                  "retry the recipe; the failed step is recorded locally",
                                  {}};
          recordAction(snapshot, QStringLiteral("erase"), parameters, false,
                       error_text(error), {}, {}, note, false);
          fail_with(error,
                    QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_reboot")) {
    const QString target_text = text(step.arguments.value("target", std::string()));
    const auto target = domain::reboot_target_from_token(bytes(target_text));
    if (!target.has_value() || *target == domain::RebootTarget::Edl) {
      const core::Error error{core::ErrorCode::Usage, "不支持的重启目标",
                              "use system, recovery, bootloader or fastbootd", {}};
      recordAction(snapshot, QStringLiteral("reboot"),
                   nlohmann::json{{"target", bytes(target_text)}}, false,
                   error_text(error), {}, {}, note, false);
      fail_with(error, QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
      return;
    }
    QString previous_state_token;
    const QVector<DeviceRecord>& records = devices_->records();
    if (selected_index_ >= 0 && selected_index_ < records.size()) {
      previous_state_token = records.at(selected_index_).stateToken;
    }
    const std::string previous_state_bytes = bytes(previous_state_token);
    const bool has_next_step =
        recipe_replay_index_ + 1 < static_cast<int>(recipe.steps.size());
    std::optional<ReplayAfterWait> after_wait;
    if (has_next_step) {
      services::DeviceWaitMode after_mode = services::DeviceWaitMode::Adb;
      if (*target == domain::RebootTarget::Bootloader ||
          *target == domain::RebootTarget::Fastbootd) {
        after_mode = services::DeviceWaitMode::Fastboot;
      }
      const SnapshotMode previous_mode =
          snapshot_mode_from_state_token(previous_state_bytes);
      const bool previous_fastboot = previous_mode == SnapshotMode::Fastboot ||
                                     previous_mode == SnapshotMode::Fastbootd;
      const bool target_fastboot = after_mode == services::DeviceWaitMode::Fastboot;
      ReplayAfterWait wait;
      wait.mode = after_mode;
      wait.require_leave = previous_fastboot == target_fastboot;
      wait.previous_state_token = previous_state_bytes;
      after_wait = wait;
    }
    const nlohmann::json parameters = {{"target", bytes(target_text)}};
    runAsync<core::Result<void>>(
        QStringLiteral("正在回放配方：重启到 %1…").arg(target_text),
        [tools, processes, serial, target = *target] {
          services::RebootService service;
          services::RebootRequest request;
          request.serial = serial;
          request.target = target;
          request.confirmed = true;
          request.confirmation_token =
              services::reboot_confirmation_token(serial, target);
          return service.reboot(request, tools, processes);
        },
        [this, advance, fail_with, cancel_requested, parameters, note, one_based_index,
         snapshot, after_wait, target_text](core::Result<void> result) {
          if (!result.ok()) {
            recordAction(snapshot, QStringLiteral("reboot"), parameters, false,
                         error_text(result.error()), {}, {}, note, false);
            fail_with(result.error(),
                      QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
            return;
          }
          recordAction(snapshot, QStringLiteral("reboot"), parameters, true, {}, {}, {},
                       note, false);
          appendLog(QStringLiteral("配方回放步骤完成：重启到 %1").arg(target_text));
          recipe_replay_after_wait_ = after_wait;
          if (cancel_requested()) {
            cancelRecipeReplayInternal();
            return;
          }
          advance();
        },
        [this, advance, fail_with, parameters, note, one_based_index, snapshot] {
          const core::Error error{core::ErrorCode::Internal,
                                  "配方回放步骤在后台执行失败",
                                  "retry the recipe; the failed step is recorded locally",
                                  {}};
          recordAction(snapshot, QStringLiteral("reboot"), parameters, false,
                       error_text(error), {}, {}, note, false);
          fail_with(error,
                    QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_backup")) {
    const QString partition = text(step.arguments.value("partition", std::string()));
    const std::filesystem::path backups = ai_->paths().backups_dir();
    std::error_code ec;
    std::filesystem::create_directories(backups, ec);
    if (ec) {
      const core::Error error{core::ErrorCode::IoError, "无法创建备份目录",
                              "check the data directory and disk space", {}};
      recordAction(snapshot, QStringLiteral("backup"),
                   nlohmann::json{{"partition", bytes(partition)}}, false,
                   error_text(error), {}, {}, note, false);
      fail_with(error, QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
      return;
    }
    const QString stamp =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString output_name = QStringLiteral("recipe-%1-%2-%3.img")
                              .arg(safe_file_component(recipe_replay_serial_),
                                   safe_file_component(partition), stamp);
    int suffix = 1;
    while (QFileInfo::exists(text(platform::path_to_utf8(backups / bytes(output_name))))) {
      output_name = QStringLiteral("recipe-%1-%2-%3-%4.img")
                        .arg(safe_file_component(recipe_replay_serial_),
                             safe_file_component(partition), stamp)
                        .arg(suffix++);
    }
    const QString output_text =
        text(platform::path_to_utf8(backups / bytes(output_name)));
    const std::filesystem::path output = platform::path_from_utf8(bytes(output_text));
    const nlohmann::json parameters = {{"partition", bytes(partition)}};
    runAsync<core::Result<services::BackupResult>>(
        QStringLiteral("正在回放配方：备份 %1…").arg(partition),
        [tools, processes, serial, partition_bytes = bytes(partition), output] {
          services::BackupService service;
          services::BackupRequest request;
          request.serial = serial;
          request.partition = partition_bytes;
          request.image = output;
          return service.backup(request, tools, processes);
        },
        [this, advance, fail_with, cancel_requested, parameters, note, output_text,
         one_based_index, snapshot](core::Result<services::BackupResult> result) {
          if (!result.ok()) {
            recordAction(snapshot, QStringLiteral("backup"), parameters, false,
                         error_text(result.error()), output_text, {}, note, false);
            fail_with(result.error(),
                      QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
            return;
          }
          const services::BackupResult& value = result.value();
          recordAction(snapshot, QStringLiteral("backup"), parameters, true, {},
                       path_text(value.image), text(value.fingerprint.sha256), note,
                       false);
          appendLog(QStringLiteral("配方回放步骤完成：备份 %1 到 %2")
                        .arg(text(parameters.value("partition", std::string())),
                             path_text(value.image)));
          if (cancel_requested()) {
            cancelRecipeReplayInternal();
            return;
          }
          advance();
        },
        [this, advance, fail_with, parameters, note, output_text, one_based_index,
         snapshot] {
          const core::Error error{core::ErrorCode::Internal,
                                  "配方回放步骤在后台执行失败",
                                  "retry the recipe; the failed step is recorded locally",
                                  {}};
          recordAction(snapshot, QStringLiteral("backup"), parameters, false,
                       error_text(error), output_text, {}, note, false);
          fail_with(error,
                    QStringLiteral("配方回放第 %1 步失败").arg(one_based_index));
        });
    return;
  }

  const core::Error error{core::ErrorCode::Usage, "配方包含不支持的工具",
                          "only whitelisted liuguang action tools are allowed", {}};
  fail_with(error, QStringLiteral("配方回放失败"));
}

void AppBackend::startSmoke() {
  if (!smoke_) {
    return;
  }
  const QVector<DeviceRecord>& records = devices_->records();
  int fastboot_index = -1;
  for (int index = 0; index < records.size(); ++index) {
    if (records.at(index).fastboot) {
      fastboot_index = index;
      break;
    }
  }
  if (fastboot_index < 0) {
    appendLog(QStringLiteral("Smoke: no fastboot device found."));
    finishSmoke();
    return;
  }
  selectIndex(fastboot_index, false);
  smokeReadGetvar();
}

void AppBackend::smokeReadGetvar() {
  if (!smoke_ || selected_index_ < 0) {
    finishSmoke();
    return;
  }
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  runAsync<core::Result<services::GetvarResult>>(
      QStringLiteral("Smoke: getvar all"),
      [tools, observe, serial] {
        services::DeviceService service;
        return service.getvar(serial, "all", tools, observe);
      },
      [this](core::Result<services::GetvarResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("读取变量失败"), result.error());
          finishSmoke();
          return;
        }
        appendGetvarLog(result.value());
        smokeWait();
      },
      [this] { finishSmoke(); });
}

void AppBackend::smokeWait() {
  if (!smoke_ || selected_index_ < 0) {
    finishSmoke();
    return;
  }
  const auto tools = tools_;
  const auto observe = observationProcess();
  const std::string serial = bytes(selected_serial_);
  runAsync<core::Result<services::WaitResult>>(
      QStringLiteral("Smoke: wait for fastboot"),
      [tools, observe, serial] {
        services::DeviceService service;
        services::WaitOptions options;
        options.tools = tools;
        options.process = observe;
        options.timeout = std::chrono::seconds(5);
        options.poll_interval = std::chrono::milliseconds(500);
        return service.wait_for(serial, domain::DeviceState::Fastboot, options);
      },
      [this](core::Result<services::WaitResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("等待失败"), result.error());
          finishSmoke();
          return;
        }
        appendWaitLog(result.value());
        const QVector<DeviceRecord>& records = devices_->records();
        int adb_index = -1;
        for (int index = 0; index < records.size(); ++index) {
          if (records.at(index).stateToken == QStringLiteral("device")) {
            adb_index = index;
            break;
          }
        }
        if (adb_index < 0) {
          appendLog(QStringLiteral("Smoke: no ADB device for metrics."));
          finishSmoke();
          return;
        }
        selectIndex(adb_index, false);
        smokeMetrics();
      },
      [this] { finishSmoke(); });
}

void AppBackend::smokeMetrics() {
  if (!smoke_ || selected_index_ < 0) {
    finishSmoke();
    return;
  }
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  runAsync<core::Result<domain::DeviceMetrics>>(
      QStringLiteral("Smoke: device metrics"),
      [tools, observe, serial] {
        services::DeviceMetricsService service;
        return service.collect(serial, tools, observe);
      },
      [this](core::Result<domain::DeviceMetrics> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("设备数据采集失败"), result.error());
          finishSmoke();
          return;
        }
        applyMetrics(result.value());
        appendLog(QStringLiteral("Metrics on %1: storage=%2% memory=%3% battery=%4% cpu=%5")
                      .arg(text(result.value().serial),
                           QString::number(result.value().storage.used_percent),
                           QString::number(result.value().memory.used_percent),
                           QString::number(result.value().battery.percent),
                           QString::number(static_cast<qulonglong>(
                               result.value().cpu_frequencies.size()))));
        smokeDeviceInfo();
      },
      [this] { finishSmoke(); });
}

void AppBackend::smokeDeviceInfo() {
  if (!smoke_ || selected_index_ < 0) {
    finishSmoke();
    return;
  }
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  const QString serial_text = selected_serial_;
  runAsync<core::Result<services::DeviceInfoResult>>(
      QStringLiteral("Smoke: device info"),
      [tools, observe, serial] {
        services::DeviceInfoService service;
        return service.collect(serial, tools, observe);
      },
      [this, serial_text](core::Result<services::DeviceInfoResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("设备详情采集失败"), result.error());
          finishSmoke();
          return;
        }
        const domain::DeviceInfo& info = result.value().info;
        appendLog(QStringLiteral("Info on %1: brand=%2 model=%3 android=%4 slot=%5 "
                                 "selinux=%6")
                      .arg(serial_text, text(info.brand), text(info.model),
                           text(info.android_version), text(info.current_slot),
                           text(info.selinux)));
        for (const std::string& warning : result.value().warnings) {
          appendLog(QStringLiteral("Warning: %1").arg(text(warning)));
        }
        smokeRebootSystem();
      },
      [this] { finishSmoke(); });
}

void AppBackend::smokeRebootSystem() {
  if (!smoke_ || selected_index_ < 0) {
    finishSmoke();
    return;
  }
  quickAction(QStringLiteral("system"));
}

void AppBackend::smokeRebootFastbootd() {
  if (!smoke_) {
    return;
  }
  const QVector<DeviceRecord>& records = devices_->records();
  int fastboot_index = -1;
  for (int index = 0; index < records.size(); ++index) {
    if (records.at(index).fastboot) {
      fastboot_index = index;
      break;
    }
  }
  if (fastboot_index < 0) {
    appendLog(QStringLiteral("Smoke: no fastboot device for the reboot check."));
    finishSmoke();
    return;
  }
  selectIndex(fastboot_index, false);
  quickAction(QStringLiteral("fastbootd"));
}

void AppBackend::cancelAiAction() {
  if (ai_action_cancel_) {
    ai_action_cancel_->store(true);
  }
}

void AppBackend::executeAiAction(const QString& tool, const QJsonObject& arguments,
                                 const QJsonObject& context,
                                 AiController::ToolCompletion completion) {
  auto finished = std::make_shared<bool>(false);
  auto callback = std::make_shared<AiController::ToolCompletion>(std::move(completion));
  const auto finish = [this, finished, callback](bool ok, const QJsonObject& result,
                                                 const QString& error) {
    if (*finished) {
      return;
    }
    *finished = true;
    if (*callback) {
      (*callback)(ok, result, error);
    }
  };
  const QString serial = context.value(QStringLiteral("serial")).toString();
  ft::ai::DeviceSnapshot action_snapshot;
  action_snapshot.connected = true;
  action_snapshot.serial = bytes(serial);
  action_snapshot.model = bytes(context.value(QStringLiteral("model")).toString());
  action_snapshot.codename = bytes(context.value(QStringLiteral("codename")).toString());
  action_snapshot.android_version = bytes(context.value(QStringLiteral("android")).toString());
  action_snapshot.build = bytes(context.value(QStringLiteral("build")).toString());
  action_snapshot.ab_slot = bytes(context.value(QStringLiteral("ab_slot")).toString());
  action_snapshot.unlocked = bytes(context.value(QStringLiteral("unlocked")).toString());
  action_snapshot.mode = bytes(context.value(QStringLiteral("mode")).toString());
  action_snapshot.state = bytes(context.value(QStringLiteral("state")).toString());

  QString action_name;
  if (tool == QStringLiteral("liuguang_backup")) {
    action_name = QStringLiteral("backup");
  } else if (tool == QStringLiteral("liuguang_flash")) {
    action_name = QStringLiteral("flash");
  } else if (tool == QStringLiteral("liuguang_erase")) {
    action_name = QStringLiteral("erase");
  } else if (tool == QStringLiteral("liuguang_reboot")) {
    action_name = QStringLiteral("reboot");
  }
  nlohmann::json action_parameters = nlohmann::json::object();
  for (const char* key : {"partition", "image", "target"}) {
    const QJsonValue value = arguments.value(QLatin1String(key));
    if (value.isString()) {
      action_parameters[key] = bytes(value.toString());
    }
  }
  const QString action_file =
      tool == QStringLiteral("liuguang_flash")
          ? arguments.value(QStringLiteral("image")).toString()
          : QString();
  const auto fail = [this, finish, tool, action_snapshot, action_name, action_parameters,
                     action_file](const QString& message) {
    appendLog(QStringLiteral("AI 动作 %1 未执行：%2").arg(tool, message));
    if (!action_name.isEmpty()) {
      recordAction(action_snapshot, action_name, action_parameters, false, message,
                   action_file, {}, {}, true);
    }
    notifications_->fail(QString(), QStringLiteral("AI 动作未执行"), message);
    finish(false, QJsonObject(), message);
  };

  if (busy_ || !started_ || recipeReplayBlocking()) {
    fail(QStringLiteral("流光当前有操作正在进行，请稍后重试"));
    return;
  }
  if (serial.isEmpty() || serial != selected_serial_) {
    fail(QStringLiteral("确认弹窗中的设备已切换或断开，操作未执行"));
    return;
  }
  const std::string serial_bytes = bytes(serial);
  const std::optional<std::string> serial_optional = serial_bytes;
  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto processes = operationProcesses();
  const auto error_message = [](const core::Error& error) {
    QString message = text(error.message);
    if (!error.hint.empty()) {
      message += QStringLiteral("（") + text(error.hint) + QStringLiteral("）");
    }
    return message;
  };

  QJsonObject success;
  success.insert(QStringLiteral("tool"), tool);
  success.insert(QStringLiteral("serial"), serial);
  success.insert(QStringLiteral("status"), QStringLiteral("completed"));

  if (demo_) {
    success.insert(QStringLiteral("message"), QStringLiteral("演示模式：已模拟执行，未调用真实工具"));
    const QString label = tool;
    runDemoAsync(QStringLiteral("正在模拟 AI 操作…"), 800,
                 [this, finish, success, label] {
                   appendLog(QStringLiteral("AI 动作（演示）：%1").arg(label));
                   notifications_->succeed(QString(), QStringLiteral("AI 动作完成"), label);
                   finish(true, success, {});
                 });
    return;
  }

  if (tool == QStringLiteral("liuguang_backup")) {
    const QString partition = arguments.value(QStringLiteral("partition")).toString();
    const QString backups_dir = context.value(QStringLiteral("backups_dir")).toString();
    if (partition.isEmpty() || backups_dir.isEmpty()) {
      fail(QStringLiteral("备份参数不完整"));
      return;
    }
    QString safe_serial;
    for (const QChar character : serial) {
      safe_serial.append(character.isLetterOrNumber() || character == QLatin1Char('-') ||
                                 character == QLatin1Char('_') || character == QLatin1Char('.')
                             ? character
                             : QLatin1Char('_'));
    }
    QString safe_partition;
    for (const QChar character : partition) {
      safe_partition.append(character.isLetterOrNumber() || character == QLatin1Char('-') ||
                                    character == QLatin1Char('_') || character == QLatin1Char('.')
                                ? character
                                : QLatin1Char('_'));
    }
    QDir dir(backups_dir);
    if (!dir.mkpath(QStringLiteral("."))) {
      fail(QStringLiteral("无法创建备份目录"));
      return;
    }
    const QString stamp =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString image_path = dir.filePath(
        QStringLiteral("%1-%2-%3.img").arg(safe_serial, safe_partition, stamp));
    int suffix = 1;
    while (QFileInfo::exists(image_path)) {
      image_path = dir.filePath(
          QStringLiteral("%1-%2-%3-%4.img").arg(safe_serial, safe_partition, stamp).arg(suffix++));
    }
    const std::filesystem::path output =
        platform::path_from_utf8(bytes(image_path));
    const nlohmann::json parameters = {{"partition", bytes(partition)}};
    const QString base_message = QStringLiteral("AI 正在备份分区 %1…").arg(partition);
    runAiActionAsync<core::Result<services::BackupResult>>(
        base_message,
        [tools, observe, processes, serial_optional, serial_bytes, partition, output,
         base_message](const AsyncTaskControl& control) {
          auto wait = wait_for_action_mode(
              serial_bytes, services::DeviceWaitMode::Fastboot, "fastboot",
              control.cancelled, control.set_title, control.set_cancellable, tools,
              observe, true, false, {}, base_message);
          if (!wait.ok) {
            return core::Result<services::BackupResult>{wait.error};
          }
          if (control.cancelled && control.cancelled->load()) {
            return core::Result<services::BackupResult>{mode_wait_cancelled_error(
                serial_bytes, "fastboot", services::DeviceWaitMode::Fastboot)};
          }
          services::BackupService service;
          services::BackupRequest request;
          request.serial = serial_optional;
          request.partition = bytes(partition);
          request.image = output;
          return service.backup(request, tools, processes);
        },
        [this, finish, success, error_message, image_path, partition, action_snapshot,
         parameters](core::Result<services::BackupResult> result) {
          if (!result.ok()) {
            recordAction(action_snapshot, QStringLiteral("backup"), parameters, false,
                         error_text(result.error()), image_path, {}, {}, true);
            appendErrorLog(result.error());
            notifications_->fail(QString(), QStringLiteral("AI 备份失败"),
                                 error_message(result.error()));
            finish(false, QJsonObject(), error_message(result.error()));
            return;
          }
          const services::BackupResult& value = result.value();
          recordAction(action_snapshot, QStringLiteral("backup"), parameters, true, {},
                       path_text(value.image), text(value.fingerprint.sha256), {}, true);
          appendLog(QStringLiteral("AI 备份完成：%1（%2）")
                        .arg(path_text(value.image), text(value.partition)));
          notifications_->succeed(QString(), QStringLiteral("AI 备份完成"),
                                  path_text(value.image));
          QJsonObject payload = success;
          payload.insert(QStringLiteral("partition"), partition);
          payload.insert(QStringLiteral("image"), path_text(value.image));
          payload.insert(QStringLiteral("manifest"), path_text(value.manifest));
          payload.insert(QStringLiteral("sha256"), text(value.fingerprint.sha256));
          payload.insert(QStringLiteral("size"),
                         static_cast<double>(value.fingerprint.size));
          finish(true, payload, {});
        },
        [this, finish, error_message, action_snapshot, parameters, image_path] {
          recordAction(action_snapshot, QStringLiteral("backup"), parameters, false,
                       QStringLiteral("备份在后台执行失败"), image_path, {}, {}, true);
          notifications_->fail(QString(), QStringLiteral("AI 备份失败"),
                               QStringLiteral("备份在后台执行失败"));
          finish(false, QJsonObject(), QStringLiteral("备份在后台执行失败"));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_flash")) {
    const QString partition = arguments.value(QStringLiteral("partition")).toString();
    const QString image = arguments.value(QStringLiteral("image")).toString();
    if (partition.isEmpty() || image.isEmpty()) {
      fail(QStringLiteral("刷入参数不完整"));
      return;
    }
    const std::filesystem::path image_path =
        platform::path_from_utf8(bytes(image));
    auto image_sha = std::make_shared<std::string>();
    const nlohmann::json parameters = {{"partition", bytes(partition)},
                                      {"image", bytes(image)}};
    const QString base_message = QStringLiteral("AI 正在刷入镜像到 %1…").arg(partition);
    runAiActionAsync<core::Result<void>>(
        base_message,
        [tools, observe, processes, serial_optional, serial_bytes, partition, image_path,
         image_sha, base_message](const AsyncTaskControl& control) {
          auto wait = wait_for_action_mode(
              serial_bytes, services::DeviceWaitMode::Fastboot, "fastboot",
              control.cancelled, control.set_title, control.set_cancellable, tools,
              observe, true, false, {}, base_message);
          if (!wait.ok) {
            return core::Result<void>{wait.error};
          }
          if (control.cancelled && control.cancelled->load()) {
            return core::Result<void>{mode_wait_cancelled_error(
                serial_bytes, "fastboot", services::DeviceWaitMode::Fastboot)};
          }
          services::FlashService service;
          services::FlashRequest request;
          request.serial = serial_optional;
          request.partition = bytes(partition);
          request.image = image_path;
          auto prepared = service.prepare_flash(request, tools, observe);
          if (!prepared.ok()) {
            return core::Result<void>{prepared.error()};
          }
          if (!prepared.value().image_fingerprint.has_value()) {
            return core::Result<void>{core::Error{
                core::ErrorCode::Internal, "flash preparation produced no image fingerprint",
                "verify the image path and retry", {}}};
          }
          *image_sha = prepared.value().image_fingerprint->sha256;
          request.confirmed = true;
          request.confirmation_token = services::flash_confirmation_token(
              serial_bytes, bytes(partition), *prepared.value().image_fingerprint);
          return service.flash(request, tools, processes);
        },
        [this, finish, success, error_message, partition, image, image_sha,
         action_snapshot, parameters](
            core::Result<void> result) {
          if (!result.ok()) {
            recordAction(action_snapshot, QStringLiteral("flash"), parameters, false,
                         error_text(result.error()), image, text(*image_sha), {}, true);
            appendErrorLog(result.error());
            notifications_->fail(QString(), QStringLiteral("AI 刷入失败"),
                                 error_message(result.error()));
            finish(false, QJsonObject(), error_message(result.error()));
            return;
          }
          recordAction(action_snapshot, QStringLiteral("flash"), parameters, true, {},
                       image, text(*image_sha), {}, true);
          appendLog(QStringLiteral("AI 刷入完成：%1 -> %2").arg(partition, image));
          notifications_->succeed(QString(), QStringLiteral("AI 刷入完成"),
                                  QStringLiteral("%1 -> %2").arg(partition, image));
          QJsonObject payload = success;
          payload.insert(QStringLiteral("partition"), partition);
          payload.insert(QStringLiteral("image"), image);
          finish(true, payload, {});
        },
        [this, finish, image, image_sha, action_snapshot, parameters] {
          recordAction(action_snapshot, QStringLiteral("flash"), parameters, false,
                       QStringLiteral("刷入在后台执行失败"), image, text(*image_sha), {},
                       true);
          notifications_->fail(QString(), QStringLiteral("AI 刷入失败"),
                               QStringLiteral("刷入在后台执行失败"));
          finish(false, QJsonObject(), QStringLiteral("刷入在后台执行失败"));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_erase")) {
    const QString partition = arguments.value(QStringLiteral("partition")).toString();
    if (partition.isEmpty()) {
      fail(QStringLiteral("擦除参数不完整"));
      return;
    }
    const nlohmann::json parameters = {{"partition", bytes(partition)}};
    const QString base_message = QStringLiteral("AI 正在擦除分区 %1…").arg(partition);
    runAiActionAsync<core::Result<void>>(
        base_message,
        [tools, observe, processes, serial_optional, serial_bytes, partition,
         base_message](const AsyncTaskControl& control) {
          auto wait = wait_for_action_mode(
              serial_bytes, services::DeviceWaitMode::Fastboot, "fastboot",
              control.cancelled, control.set_title, control.set_cancellable, tools,
              observe, true, false, {}, base_message);
          if (!wait.ok) {
            return core::Result<void>{wait.error};
          }
          if (control.cancelled && control.cancelled->load()) {
            return core::Result<void>{mode_wait_cancelled_error(
                serial_bytes, "fastboot", services::DeviceWaitMode::Fastboot)};
          }
          services::FlashService service;
          services::EraseRequest request;
          request.serial = serial_optional;
          request.partition = bytes(partition);
          request.confirmed = true;
          request.confirmation_token =
              services::erase_confirmation_token(serial_bytes, bytes(partition));
          return service.erase(request, tools, processes);
        },
        [this, finish, success, error_message, partition, action_snapshot, parameters](
            core::Result<void> result) {
          if (!result.ok()) {
            recordAction(action_snapshot, QStringLiteral("erase"), parameters, false,
                         error_text(result.error()), {}, {}, {}, true);
            appendErrorLog(result.error());
            notifications_->fail(QString(), QStringLiteral("AI 擦除失败"),
                                 error_message(result.error()));
            finish(false, QJsonObject(), error_message(result.error()));
            return;
          }
          recordAction(action_snapshot, QStringLiteral("erase"), parameters, true, {},
                       {}, {}, {}, true);
          appendLog(QStringLiteral("AI 擦除完成：%1").arg(partition));
          notifications_->succeed(QString(), QStringLiteral("AI 擦除完成"), partition);
          QJsonObject payload = success;
          payload.insert(QStringLiteral("partition"), partition);
          finish(true, payload, {});
        },
        [this, finish, action_snapshot, parameters] {
          recordAction(action_snapshot, QStringLiteral("erase"), parameters, false,
                       QStringLiteral("擦除在后台执行失败"), {}, {}, {}, true);
          notifications_->fail(QString(), QStringLiteral("AI 擦除失败"),
                               QStringLiteral("擦除在后台执行失败"));
          finish(false, QJsonObject(), QStringLiteral("擦除在后台执行失败"));
        });
    return;
  }

  if (tool == QStringLiteral("liuguang_reboot")) {
    const QString target_text = arguments.value(QStringLiteral("target")).toString();
    const auto target = domain::reboot_target_from_token(bytes(target_text));
    if (!target.has_value() || *target == domain::RebootTarget::Edl) {
      fail(QStringLiteral("不支持的重启目标"));
      return;
    }
    const nlohmann::json parameters = {{"target", bytes(target_text)}};
    const services::DeviceWaitMode wait_mode = wait_mode_for_reboot_target(*target);
    const QString base_message = QStringLiteral("AI 正在重启设备…");
    runAiActionAsync<core::Result<void>>(
        base_message,
        [tools, observe, processes, serial_optional, serial_bytes, target = *target,
         target_text, wait_mode, base_message](const AsyncTaskControl& control) {
          if (control.cancelled && control.cancelled->load()) {
            return core::Result<void>{mode_wait_cancelled_error(
                serial_bytes, bytes(target_text), wait_mode)};
          }
          std::string previous_state_token;
          bool previous_fastboot = false;
          services::DeviceService device_service;
          auto listed = device_service.list(tools, observe);
          if (listed.ok()) {
            for (const domain::DeviceGroup& group : listed.value().devices) {
              if (group.serial != serial_bytes) {
                continue;
              }
              previous_state_token = std::string(domain::to_string(group.state));
              previous_fastboot =
                  group.state == domain::DeviceState::Fastboot ||
                  group.state == domain::DeviceState::Fastbootd;
              break;
            }
          }
          services::RebootService service;
          services::RebootRequest request;
          request.serial = serial_optional;
          request.target = target;
          request.confirmed = true;
          request.confirmation_token =
              services::reboot_confirmation_token(serial_bytes, target);
          auto rebooted = service.reboot(request, tools, processes);
          if (!rebooted.ok()) {
            return rebooted;
          }
          const bool target_fastboot =
              wait_mode == services::DeviceWaitMode::Fastboot;
          auto wait = wait_for_action_mode(
              serial_bytes, wait_mode, bytes(target_text), control.cancelled,
              control.set_title, control.set_cancellable, tools, observe, false,
              previous_fastboot == target_fastboot, previous_state_token,
              base_message);
          if (!wait.ok) {
            return core::Result<void>{wait.error};
          }
          return core::Result<void>{};
        },
        [this, finish, success, error_message, target_text, action_snapshot, parameters](
            core::Result<void> result) {
          if (!result.ok()) {
            recordAction(action_snapshot, QStringLiteral("reboot"), parameters, false,
                         error_text(result.error()), {}, {}, {}, true);
            appendErrorLog(result.error());
            notifications_->fail(QString(), QStringLiteral("AI 重启失败"),
                                 error_message(result.error()));
            finish(false, QJsonObject(), error_message(result.error()));
            return;
          }
          recordAction(action_snapshot, QStringLiteral("reboot"), parameters, true, {},
                       {}, {}, {}, true);
          appendLog(QStringLiteral("AI 重启完成：%1").arg(target_text));
          notifications_->succeed(QString(), QStringLiteral("AI 重启完成"), target_text);
          QJsonObject payload = success;
          payload.insert(QStringLiteral("target"), target_text);
          finish(true, payload, {});
        },
        [this, finish, action_snapshot, parameters] {
          recordAction(action_snapshot, QStringLiteral("reboot"), parameters, false,
                       QStringLiteral("重启在后台执行失败"), {}, {}, {}, true);
          notifications_->fail(QString(), QStringLiteral("AI 重启失败"),
                               QStringLiteral("重启在后台执行失败"));
          finish(false, QJsonObject(), QStringLiteral("重启在后台执行失败"));
        });
    return;
  }

  fail(QStringLiteral("未知的动作工具"));
}

ft::ai::DeviceSnapshot AppBackend::aiDeviceSnapshot() const {
  ft::ai::DeviceSnapshot snapshot;
  if (selected_index_ < 0) {
    snapshot.connected = false;
    snapshot.state = bytes(QStringLiteral("未选择设备"));
    return snapshot;
  }
  snapshot.connected = true;
  snapshot.serial = bytes(selected_serial_);
  snapshot.state = bytes(selected_state_label_);

  const auto detail_value = [this](const QString& label) -> QString {
    for (const QVariant& item : left_details_) {
      const QVariantMap row = item.toMap();
      if (row.value(QStringLiteral("label")).toString() == label) {
        return row.value(QStringLiteral("value")).toString();
      }
    }
    for (const QVariant& item : right_details_) {
      const QVariantMap row = item.toMap();
      if (row.value(QStringLiteral("label")).toString() == label) {
        return row.value(QStringLiteral("value")).toString();
      }
    }
    return {};
  };
  const auto is_unknown = [](const QString& value) {
    return is_unknown_device_value(value);
  };
  const auto unlocked_token = [](const QString& value) -> QString {
    const QString lowered = value.trimmed().toLower();
    if (lowered == QStringLiteral("yes") || lowered == QStringLiteral("true") ||
        lowered == QStringLiteral("1") || lowered == QStringLiteral("unlocked") ||
        lowered == QStringLiteral("已解锁")) {
      return QStringLiteral("unlocked");
    }
    if (lowered == QStringLiteral("no") || lowered == QStringLiteral("false") ||
        lowered == QStringLiteral("0") || lowered == QStringLiteral("locked") ||
        lowered == QStringLiteral("已锁定")) {
      return QStringLiteral("locked");
    }
    return value.trimmed();
  };

  QString state_token;
  const QVector<DeviceRecord>& records = devices_->records();
  if (selected_index_ >= 0 && selected_index_ < records.size()) {
    state_token = records.at(selected_index_).stateToken;
  }
  if (state_token == QStringLiteral("fastboot")) {
    snapshot.mode = "fastboot";
  } else if (state_token == QStringLiteral("fastbootd")) {
    snapshot.mode = "fastbootd";
  } else if (state_token == QStringLiteral("device") ||
             state_token == QStringLiteral("recovery") ||
             state_token == QStringLiteral("sideload") ||
             state_token == QStringLiteral("unauthorized") ||
             state_token == QStringLiteral("offline") ||
             state_token == QStringLiteral("authorizing")) {
    snapshot.mode = "adb";
  } else {
    snapshot.mode = bytes(state_token);
  }

  QString model;
  QString codename;
  QString android;
  QString build;
  QString slot;
  QString unlocked;

  const bool mode_fields_current = !details_pending_;
  if (mode_fields_current && selected_adb_ && adb_info_.has_value() &&
      adb_info_serial_ == selected_serial_) {
    const domain::DeviceInfo& info = *adb_info_;
    model = text(info.model);
    codename = text(info.codename);
    android = text(info.android_version);
    build = text(info.build);
    slot = text(info.current_slot);
    if (info.unlocked.has_value()) {
      unlocked = *info.unlocked ? QStringLiteral("unlocked") : QStringLiteral("locked");
    }
  }

  if (mode_fields_current && getvar_serial_ == selected_serial_ &&
      !getvar_entries_.empty()) {
    if (model.isEmpty()) {
      model = valueFromGetvar({"model", "product"});
    }
    if (codename.isEmpty()) {
      codename = valueFromGetvar({"product", "device"});
    }
    if (android.isEmpty()) {
      android = valueFromGetvar({"version-os", "android-version", "release-version"});
    }
    if (build.isEmpty()) {
      build = valueFromGetvar({"build-version", "version-incremental", "build-number",
                               "version-display"});
    }
    if (slot.isEmpty()) {
      slot = valueFromGetvar({"current-slot"});
    }
    if (unlocked.isEmpty()) {
      const QString raw = valueFromGetvar({"unlocked", "device-unlocked"});
      if (!raw.isEmpty()) {
        unlocked = unlocked_token(raw);
      }
    }
  }

  if (is_unknown(model)) {
    model = detail_value(QStringLiteral("型号"));
    if (is_unknown(model)) {
      model = selected_model_;
    }
    if (is_unknown(model)) {
      const ConfirmedIdentity identity =
          snapshot_tracker_.identity_for(bytes(selected_serial_));
      if (!identity.model.empty()) {
        model = text(identity.model);
      }
    }
  }
  if (is_unknown(codename)) {
    codename = detail_value(QStringLiteral("设备代号"));
    if (is_unknown(codename)) {
      codename = selected_codename_;
    }
    if (is_unknown(codename)) {
      const ConfirmedIdentity identity =
          snapshot_tracker_.identity_for(bytes(selected_serial_));
      if (!identity.codename.empty()) {
        codename = text(identity.codename);
      }
    }
  }
  if (is_unknown(android)) {
    android = detail_value(QStringLiteral("安卓版本"));
  }
  if (is_unknown(build)) {
    build = detail_value(QStringLiteral("系统构建"));
  }
  if (is_unknown(slot)) {
    slot = detail_value(QStringLiteral("当前槽位"));
    if (is_unknown(slot)) {
      const QString ab = detail_value(QStringLiteral("A/B 分区"));
      const qsizetype marker = ab.indexOf(QStringLiteral("槽 "));
      if (marker >= 0) {
        slot = ab.mid(marker + 2).trimmed();
      }
    }
  }
  if (is_unknown(unlocked)) {
    unlocked = unlocked_token(detail_value(QStringLiteral("解锁状态")));
  }

  snapshot.model = is_unknown(model) ? std::string() : bytes(model);
  snapshot.codename = is_unknown(codename) ? std::string() : bytes(codename);
  snapshot.android_version = is_unknown(android) ? std::string() : bytes(android);
  snapshot.build = is_unknown(build) ? std::string() : bytes(build);
  snapshot.ab_slot = is_unknown(slot) ? std::string() : bytes(slot);
  snapshot.unlocked = is_unknown(unlocked) ? std::string() : bytes(unlocked);
  return snapshot;
}

ft::ai::DeviceSnapshot AppBackend::currentDeviceSnapshot() const {
  return aiDeviceSnapshot();
}

}  // namespace ft::gui
