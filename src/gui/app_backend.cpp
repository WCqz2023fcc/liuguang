#include "gui/app_backend.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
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

QString command_text(const domain::Command& command) {
  QStringList parts;
  for (const std::string& arg : command.argv) {
    parts << text(arg);
  }
  return parts.join(QLatin1Char(' '));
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

struct RestorePreparation {
  bool ok = false;
  core::Error error;
  services::VerifyResult verified;
  services::PreparedOperation prepared;
};

struct AdbDashboardData {
  core::Result<domain::DeviceMetrics> metrics;
  core::Result<services::DeviceInfoResult> info;
};

}  // namespace

AppBackend::AppBackend(QObject* parent)
    : QObject(parent), devices_(new DeviceListModel(this)) {
  resource_caption_ = QStringLiteral("ADB 设备");
  resource_hint_ = QStringLiteral(
      "选择已授权的 ADB 设备后，通过 adb shell 采集内部存储、运行内存、电池和 CPU 频率");
  storage_detail_ = QStringLiteral("—");
  memory_detail_ = QStringLiteral("—");
  battery_detail_ = QStringLiteral("—");
}

AppBackend::~AppBackend() = default;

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

void AppBackend::emitFailure(const QString& title, const core::Error& error) {
  appendErrorLog(error);
  emit errorOccurred(error_to_map(title, error));
}

void AppBackend::emitUsageFailure(const QString& title, const QString& message,
                                  const QString& hint) {
  emitFailure(title, core::Error{core::ErrorCode::Usage, bytes(message), bytes(hint)});
}

void AppBackend::setBusy(bool busy, const QString& text_value) {
  const bool changed = busy_ != busy || busy_text_ != text_value;
  busy_ = busy;
  busy_text_ = busy ? text_value : QString();
  if (changed) {
    emit busyChanged();
  }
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
  emit completionMessage(title, message, tone);
}

void AppBackend::runDemoAsync(const QString& message, int delay_ms,
                              std::function<void()> done) {
  if (busy_) {
    return;
  }
  setBusy(true, message);
  QTimer::singleShot(delay_ms, this, [this, done = std::move(done)]() {
    setBusy(false, {});
    done();
  });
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
}

DeviceRecord AppBackend::recordForGroup(const domain::DeviceGroup& group) const {
  DeviceRecord record;
  record.serial = text(group.serial);
  record.stateToken = text(domain::to_string(group.state));
  record.stateLabel = state_label(group.state);
  record.tone = state_tone(group.state);
  record.fastboot = group.state == domain::DeviceState::Fastboot ||
                    group.state == domain::DeviceState::Fastbootd;

  QString model;
  QString codename;
  for (const domain::Device& observation : group.observations) {
    const auto model_found = observation.properties.find("model");
    if (model_found != observation.properties.end() && !model_found->second.empty()) {
      model = text(model_found->second);
    }
    const auto device_found = observation.properties.find("device");
    if (device_found != observation.properties.end() && !device_found->second.empty()) {
      codename = text(device_found->second);
    }
  }
  record.model = model.isEmpty() ? QStringLiteral("未知设备") : model;
  record.codename = codename.isEmpty() ? QStringLiteral("—") : codename;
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
  if (desired < 0 && groups_.size() == 1) {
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
  const bool previous_fastboot = selected_fastboot_;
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
    } else if (static_cast<std::size_t>(index) < groups_.size()) {
      selected_group_ = groups_[static_cast<std::size_t>(index)];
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
  }

  if (selected_serial_ != previous_serial || selected_adb_ != previous_adb ||
      selected_fastboot_ != previous_fastboot) {
    getvar_entries_.clear();
    getvar_serial_.clear();
    adb_info_.reset();
    adb_info_serial_.clear();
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
    const QString model = !text(info.model).isEmpty() ? text(info.model)
                                                      : propertyFromSelected("model");
    const QString codename = !text(info.codename).isEmpty()
                                 ? text(info.codename)
                                 : propertyFromSelected("device");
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
  const QString model = !propertyFromSelected("model").isEmpty()
                            ? propertyFromSelected("model")
                            : valueFromGetvar({"model", "product"});
  const QString codename = !propertyFromSelected("device").isEmpty()
                               ? propertyFromSelected("device")
                               : valueFromGetvar({"product", "device"});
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

void AppBackend::fetchAdbData(bool finish_initial_load) {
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
  runAsync<AdbDashboardData>(
      QStringLiteral("正在采集设备数据…"),
      [tools, observe, serial] {
        services::DeviceInfoService info_service;
        services::DeviceMetricsService metrics_service;
        return AdbDashboardData{metrics_service.collect(serial, tools, observe),
                                info_service.collect(serial, tools, observe)};
      },
      [this, finish_initial_load, requested_serial](AdbDashboardData data) {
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
          if (selected_serial_ == requested_serial && selected_adb_) {
            adb_info_ = info_result.info;
            adb_info_serial_ = requested_serial;
            rebuildDetails();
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
          if (selected_serial_ == requested_serial && selected_adb_) {
            adb_info_.reset();
            adb_info_serial_.clear();
            rebuildDetails();
          }
        }

        if (data.metrics.ok()) {
          if (selected_serial_ == requested_serial && selected_adb_) {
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
          if (selected_serial_ == requested_serial) {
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
      [this, finish_initial_load, requested_serial] {
        if (selected_serial_ == requested_serial && selected_adb_) {
          adb_info_.reset();
          adb_info_serial_.clear();
          rebuildDetails();
        }
        setMetricsUnavailable(QStringLiteral("采集失败"),
                              QStringLiteral("设备数据采集失败，详见运行日志"),
                              QStringLiteral("不可用"));
        if (finish_initial_load) {
          finishInitialLoad();
        }
      });
}

void AppBackend::selectDevice(const QString& serial) {
  if (busy_) {
    return;
  }
  const QVector<DeviceRecord>& records = devices_->records();
  for (int index = 0; index < records.size(); ++index) {
    if (records.at(index).serial == serial) {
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
        return service.list(tools, observe);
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

void AppBackend::fetchGetvar(const QString& variable, bool manual, bool finish_initial_load) {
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
  const std::string variable_bytes = bytes(normalized);
  const QString message = manual ? QStringLiteral("正在读取 Fastboot 变量…")
                                 : QStringLiteral("正在读取设备详情…");
  runAsync<core::Result<services::GetvarResult>>(
      message,
      [tools, observe, serial, variable_bytes] {
        services::DeviceService service;
        return service.getvar(serial, variable_bytes, tools, observe);
      },
      [this, manual, normalized, finish_initial_load](
          core::Result<services::GetvarResult> result) {
        if (!result.ok()) {
          if (manual) {
            emitFailure(QStringLiteral("读取变量失败"), result.error());
          } else {
            appendLog(QStringLiteral("Warning: 自动读取设备详情失败：%1")
                          .arg(text(result.error().message)));
          }
          if (finish_initial_load) {
            finishInitialLoad();
          }
          return;
        }
        const services::GetvarResult& value = result.value();
        if (normalized == QStringLiteral("all")) {
          getvar_serial_ = text(value.serial);
          getvar_entries_ = value.entries;
          if (selected_serial_ == getvar_serial_) {
            rebuildDetails();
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
      [this, finish_initial_load] {
        if (finish_initial_load) {
          finishInitialLoad();
        }
      });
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
  if (busy_ || !started_) {
    return;
  }
  if (selected_index_ < 0) {
    emitUsageFailure(QStringLiteral("无法重启"), QStringLiteral("请先选择设备"),
                     QStringLiteral("在页面右下角选择目标设备"));
    return;
  }
  const QString serial_text = selected_serial_;
  PendingAction pending;
  pending.kind = PendingKind::EnterFastboot;
  pending.serial = bytes(serial_text);
  pending.risk_note = domain::reboot_risk_note(domain::RebootTarget::Bootloader);
  pending_ = pending;

  QVariantMap request;
  request.insert(QStringLiteral("operation"), QStringLiteral("fastboot"));
  request.insert(QStringLiteral("title"), QStringLiteral("确认重启到 Fastboot"));
  request.insert(QStringLiteral("confirmLabel"), QStringLiteral("重启到 Fastboot"));
  request.insert(QStringLiteral("risk"), text(pending.risk_note));
  request.insert(QStringLiteral("serial"), serial_text);
  request.insert(QStringLiteral("target"), QStringLiteral("bootloader"));
  QString summary =
      QStringLiteral("目标设备：%1（%2）\n当前状态：%3\n操作：调用 enter_fastboot 检查设备"
                     "状态，必要时执行 adb reboot bootloader，并等待进入 Fastboot")
          .arg(selected_model_, serial_text,
               selected_state_label_.isEmpty() ? QStringLiteral("—") : selected_state_label_);
  if (demo_) {
    summary += QStringLiteral("\n\n演示模式不会执行真实重启");
  }
  request.insert(QStringLiteral("summary"), summary);
  request.insert(
      QStringLiteral("note"),
      demo_ ? QStringLiteral("演示模式：确认后仅模拟进入 Fastboot，不执行真实命令")
            : QStringLiteral("确认后会重新检查设备状态与唯一选中设备，并等待设备进入 "
                             "Fastboot，状态或连接发生变化时不会执行重启"));
  emit confirmationRequested(request);
}

void AppBackend::quickAction(const QString& action) {
  if (busy_ || !started_) {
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
  if (demo_) {
    PendingAction pending;
    pending.kind = PendingKind::Reboot;
    pending.serial = bytes(serial_text);
    pending.reboot_target = target;
    pending.risk_note = domain::reboot_risk_note(target);
    pending_ = pending;

    QVariantMap request;
    request.insert(QStringLiteral("operation"), QStringLiteral("reboot"));
    request.insert(QStringLiteral("title"), QStringLiteral("确认重启到 %1").arg(label));
    request.insert(QStringLiteral("confirmLabel"), QStringLiteral("重启到 %1").arg(label));
    request.insert(QStringLiteral("risk"), text(pending.risk_note));
    request.insert(QStringLiteral("serial"), serial_text);
    request.insert(QStringLiteral("target"), text(domain::to_string(target)));
    request.insert(QStringLiteral("summary"),
                   QStringLiteral("目标设备：%1（%2）\n当前状态：%3\n重启目标：%4\n\n"
                                  "演示模式不会执行真实重启")
                       .arg(selected_model_, serial_text,
                            selected_state_label_.isEmpty() ? QStringLiteral("—")
                                                            : selected_state_label_,
                            label));
    request.insert(QStringLiteral("note"),
                   QStringLiteral("演示模式：确认后仅模拟重启，不执行真实命令"));
    emit confirmationRequested(request);
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  runAsync<core::Result<services::PreparedReboot>>(
      QStringLiteral("正在检查设备状态…"),
      [tools, observe, serial, target] {
        services::RebootService service;
        services::RebootRequest request;
        request.serial = serial;
        request.target = target;
        return service.prepare_reboot(request, tools, observe);
      },
      [this, target, label](core::Result<services::PreparedReboot> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("无法重启到 %1").arg(label), result.error());
          if (smoke_auto_confirm_) {
            smoke_auto_confirm_ = false;
            finishSmoke();
          }
          return;
        }
        beginRebootConfirmation(result.value(), target);
      },
      [this] {
        if (smoke_auto_confirm_) {
          smoke_auto_confirm_ = false;
          finishSmoke();
        }
      });
}

void AppBackend::beginRebootConfirmation(const services::PreparedReboot& prepared,
                                         domain::RebootTarget target) {
  PendingAction pending;
  pending.kind = PendingKind::Reboot;
  pending.serial = prepared.device.serial;
  pending.reboot_target = target;
  pending.risk_note = prepared.command.risk_note;
  pending_ = pending;

  const QString label = reboot_label(target);
  const QString serial = text(prepared.device.serial);
  QVariantMap request;
  request.insert(QStringLiteral("operation"), QStringLiteral("reboot"));
  request.insert(QStringLiteral("title"), QStringLiteral("确认重启到 %1").arg(label));
  request.insert(QStringLiteral("confirmLabel"), QStringLiteral("重启到 %1").arg(label));
  request.insert(QStringLiteral("risk"), text(prepared.command.risk_note));
  request.insert(QStringLiteral("serial"), serial);
  request.insert(QStringLiteral("target"), text(domain::to_string(target)));
  request.insert(QStringLiteral("summary"),
                 QStringLiteral("目标序列号：%1\n当前状态：%2\n重启目标：%3\n命令：%4\n\n"
                                "重启会中断连接，执行前会重新检查设备状态与唯一选中设备")
                     .arg(serial, text(domain::to_string(prepared.device.state)), label,
                          command_text(prepared.command)));
  request.insert(QStringLiteral("note"),
                 QStringLiteral("确认令牌绑定当前目标序列号与重启目标，执行前会重新预检，"
                                "设备状态或选择发生变化会导致校验失败"));
  emit confirmationRequested(request);

  if (smoke_auto_confirm_) {
    appendLog(QStringLiteral("Smoke: auto-confirming reboot to '%1'.")
                  .arg(text(domain::to_string(target))));
    confirmPrepared();
  }
}

void AppBackend::prepareFlash(const QString& partition, const QString& image) {
  if (busy_ || !started_) {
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
    const QFileInfo info(clean_image);
    const std::uintmax_t size =
        info.exists() && info.isFile() && info.size() > 0
            ? static_cast<std::uintmax_t>(info.size())
            : std::uintmax_t{134217728};
    const std::string digest =
        core::sha256_hex(bytes(QStringLiteral("demo-flash\n%1\n%2\n%3")
                                   .arg(selected_serial_, clean_partition, clean_image)));
    const std::string risk =
        bytes(QStringLiteral("刷入会覆盖目标分区，错误镜像可能导致设备无法启动"
                             "请确认镜像来源和目标分区"));
    PendingAction pending;
    pending.kind = PendingKind::Flash;
    pending.serial = bytes(selected_serial_);
    pending.partition = bytes(clean_partition);
    pending.image = image_path;
    pending.fingerprint.size = size;
    pending.fingerprint.sha256 = digest;
    pending.has_fingerprint = true;
    pending.risk_note = risk;
    pending_ = pending;

    QVariantMap request;
    request.insert(QStringLiteral("operation"), QStringLiteral("flash"));
    request.insert(QStringLiteral("title"), QStringLiteral("确认刷入镜像"));
    request.insert(QStringLiteral("confirmLabel"), QStringLiteral("刷入镜像"));
    request.insert(QStringLiteral("risk"), text(risk));
    request.insert(QStringLiteral("serial"), selected_serial_);
    request.insert(QStringLiteral("partition"), clean_partition);
    request.insert(QStringLiteral("suffix"), QStringLiteral("（演示数据）"));
    request.insert(QStringLiteral("summary"),
                   QStringLiteral("目标设备：%1（%2）\n目标分区：%3\n镜像文件：%4\n"
                                  "镜像大小：%5 字节\nSHA-256：%6\n\n"
                                  "演示模式不会执行真实写入")
                       .arg(selected_model_, selected_serial_, clean_partition, clean_image,
                            QString::number(static_cast<qulonglong>(size)), text(digest)));
    emit confirmationRequested(request);
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  const std::string partition_bytes = bytes(clean_partition);
  runAsync<core::Result<services::PreparedOperation>>(
      QStringLiteral("正在预检刷写目标…"),
      [tools, observe, serial, partition_bytes, image_path] {
        services::FlashService service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = partition_bytes;
        request.image = image_path;
        return service.prepare_flash(request, tools, observe);
      },
      [this, image_path, clean_partition](core::Result<services::PreparedOperation> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("刷写预检失败"), result.error());
          return;
        }
        beginFlashConfirmation(result.value(), image_path, clean_partition);
      });
}

void AppBackend::beginFlashConfirmation(const services::PreparedOperation& prepared,
                                        const std::filesystem::path& image_path,
                                        const QString& partition) {
  if (!prepared.image_fingerprint.has_value()) {
    emitFailure(QStringLiteral("刷写预检失败"),
                core::Error{core::ErrorCode::Internal,
                            "flash preparation produced no image fingerprint",
                            "this is an internal error; retry the operation"});
    return;
  }
  const core::FileFingerprint fingerprint = *prepared.image_fingerprint;
  PendingAction pending;
  pending.kind = PendingKind::Flash;
  pending.serial = prepared.device.serial;
  pending.partition = bytes(partition);
  pending.image = image_path;
  pending.fingerprint = fingerprint;
  pending.has_fingerprint = true;
  pending.risk_note = prepared.command.risk_note;
  pending_ = pending;

  const QString serial = text(prepared.device.serial);
  const QString image_text = path_text(image_path);
  QVariantMap request;
  request.insert(QStringLiteral("operation"), QStringLiteral("flash"));
  request.insert(QStringLiteral("title"), QStringLiteral("确认刷入镜像"));
  request.insert(QStringLiteral("confirmLabel"), QStringLiteral("刷入镜像"));
  request.insert(QStringLiteral("risk"), text(prepared.command.risk_note));
  request.insert(QStringLiteral("serial"), serial);
  request.insert(QStringLiteral("partition"), partition);
  request.insert(QStringLiteral("summary"),
                 QStringLiteral("目标序列号：%1\n目标分区：%2\n镜像文件：%3\n"
                                "镜像大小：%4 字节\nSHA-256：%5")
                     .arg(serial, partition, image_text,
                          QString::number(static_cast<qulonglong>(fingerprint.size)),
                          text(fingerprint.sha256)));
  emit confirmationRequested(request);
}

void AppBackend::prepareErase(const QString& partition) {
  if (busy_ || !started_) {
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
    const std::string risk =
        bytes(QStringLiteral("擦除会清除目标分区内容，且通常无法恢复，"
                             "错误的分区可能导致设备无法启动"));
    PendingAction pending;
    pending.kind = PendingKind::Erase;
    pending.serial = bytes(selected_serial_);
    pending.partition = bytes(clean_partition);
    pending.risk_note = risk;
    pending_ = pending;

    QVariantMap request;
    request.insert(QStringLiteral("operation"), QStringLiteral("erase"));
    request.insert(QStringLiteral("title"), QStringLiteral("确认擦除分区"));
    request.insert(QStringLiteral("confirmLabel"), QStringLiteral("擦除分区"));
    request.insert(QStringLiteral("risk"), text(risk));
    request.insert(QStringLiteral("serial"), selected_serial_);
    request.insert(QStringLiteral("partition"), clean_partition);
    request.insert(QStringLiteral("summary"),
                   QStringLiteral("目标设备：%1（%2）\n目标分区：%3\n\n"
                                  "演示模式不会执行真实擦除")
                       .arg(selected_model_, selected_serial_, clean_partition));
    emit confirmationRequested(request);
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  const std::string partition_bytes = bytes(clean_partition);
  runAsync<core::Result<services::PreparedOperation>>(
      QStringLiteral("正在预检擦除目标…"),
      [tools, observe, serial, partition_bytes] {
        services::FlashService service;
        services::EraseRequest request;
        request.serial = serial;
        request.partition = partition_bytes;
        return service.prepare_erase(request, tools, observe);
      },
      [this, clean_partition](core::Result<services::PreparedOperation> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("擦除预检失败"), result.error());
          return;
        }
        beginEraseConfirmation(result.value(), clean_partition);
      });
}

void AppBackend::beginEraseConfirmation(const services::PreparedOperation& prepared,
                                        const QString& partition) {
  PendingAction pending;
  pending.kind = PendingKind::Erase;
  pending.serial = prepared.device.serial;
  pending.partition = bytes(partition);
  pending.risk_note = prepared.command.risk_note;
  pending_ = pending;

  const QString serial = text(prepared.device.serial);
  QVariantMap request;
  request.insert(QStringLiteral("operation"), QStringLiteral("erase"));
  request.insert(QStringLiteral("title"), QStringLiteral("确认擦除分区"));
  request.insert(QStringLiteral("confirmLabel"), QStringLiteral("擦除分区"));
  request.insert(QStringLiteral("risk"), text(prepared.command.risk_note));
  request.insert(QStringLiteral("serial"), serial);
  request.insert(QStringLiteral("partition"), partition);
  request.insert(QStringLiteral("summary"),
                 QStringLiteral("目标序列号：%1\n目标分区：%2").arg(serial, partition));
  emit confirmationRequested(request);
}

void AppBackend::prepareRestore(const QString& image) {
  if (busy_ || !started_) {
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
    const std::string digest = core::sha256_hex(
        bytes(QStringLiteral("demo-restore\n%1\n%2").arg(selected_serial_, clean_image)));
    const std::string risk =
        bytes(QStringLiteral("恢复会用备份镜像覆盖目标分区，如果镜像或清单不匹配，"
                             "设备可能无法启动"));
    PendingAction pending;
    pending.kind = PendingKind::Restore;
    pending.serial = bytes(selected_serial_);
    pending.partition = "boot";
    pending.image = image_path;
    pending.fingerprint.size = 67108864;
    pending.fingerprint.sha256 = digest;
    pending.has_fingerprint = true;
    pending.risk_note = risk;
    pending_ = pending;

    QVariantMap request;
    request.insert(QStringLiteral("operation"), QStringLiteral("restore"));
    request.insert(QStringLiteral("title"), QStringLiteral("确认恢复备份"));
    request.insert(QStringLiteral("confirmLabel"), QStringLiteral("恢复备份"));
    request.insert(QStringLiteral("risk"), text(risk));
    request.insert(QStringLiteral("serial"), selected_serial_);
    request.insert(QStringLiteral("partition"), QStringLiteral("boot"));
    request.insert(QStringLiteral("summary"),
                   QStringLiteral("目标设备：%1（%2）\n目标分区：boot\n镜像文件：%3\n"
                                  "SHA-256：%4\n清单文件：%3.ftbackup\n"
                                  "备份来源序列号：%2\n\n"
                                  "演示模式不会执行真实写入")
                       .arg(selected_model_, selected_serial_, clean_image, text(digest)));
    emit confirmationRequested(request);
    return;
  }

  const auto tools = tools_;
  const auto observe = observationProcess();
  const auto serial = selectedSerialBytes();
  runAsync<RestorePreparation>(
      QStringLiteral("正在校验并准备恢复…"),
      [tools, observe, serial, image_path] {
        RestorePreparation preparation;
        services::BackupService backup_service;
        auto verified = backup_service.verify(image_path);
        if (!verified.ok()) {
          preparation.error = verified.error();
          return preparation;
        }
        services::FlashService flash_service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = verified.value().partition;
        request.image = image_path;
        auto prepared = flash_service.prepare_flash(request, tools, observe);
        if (!prepared.ok()) {
          preparation.error = prepared.error();
          return preparation;
        }
        if (!prepared.value().image_fingerprint.has_value() ||
            prepared.value().image_fingerprint->sha256 != verified.value().fingerprint.sha256) {
          preparation.error =
              core::Error{core::ErrorCode::IoError,
                          "backup image changed after verification",
                          "rerun restore; the image no longer matches its manifest", {}};
          return preparation;
        }
        preparation.ok = true;
        preparation.verified = verified.value();
        preparation.prepared = prepared.value();
        return preparation;
      },
      [this, image_path](RestorePreparation preparation) {
        if (!preparation.ok) {
          emitFailure(QStringLiteral("恢复预检失败"), preparation.error);
          return;
        }
        beginRestoreConfirmation(preparation.verified, preparation.prepared, image_path);
      });
}

void AppBackend::beginRestoreConfirmation(const services::VerifyResult& verified,
                                          const services::PreparedOperation& prepared,
                                          const std::filesystem::path& image_path) {
  if (!prepared.image_fingerprint.has_value()) {
    emitFailure(QStringLiteral("恢复预检失败"),
                core::Error{core::ErrorCode::Internal,
                            "restore preparation produced no image fingerprint",
                            "this is an internal error; retry the operation"});
    return;
  }
  const core::FileFingerprint fingerprint = *prepared.image_fingerprint;
  PendingAction pending;
  pending.kind = PendingKind::Restore;
  pending.serial = prepared.device.serial;
  pending.partition = verified.partition;
  pending.image = image_path;
  pending.fingerprint = fingerprint;
  pending.has_fingerprint = true;
  pending.risk_note = prepared.command.risk_note;
  pending_ = pending;

  const QString serial = text(prepared.device.serial);
  const QString partition = text(verified.partition);
  const QString image_text = path_text(image_path);
  QVariantMap request;
  request.insert(QStringLiteral("operation"), QStringLiteral("restore"));
  request.insert(QStringLiteral("title"), QStringLiteral("确认恢复备份"));
  request.insert(QStringLiteral("confirmLabel"), QStringLiteral("恢复备份"));
  request.insert(QStringLiteral("risk"), text(prepared.command.risk_note));
  request.insert(QStringLiteral("serial"), serial);
  request.insert(QStringLiteral("partition"), partition);
  request.insert(QStringLiteral("summary"),
                 QStringLiteral("目标序列号：%1\n目标分区：%2\n镜像文件：%3\n"
                                "镜像大小：%4 字节\nSHA-256：%5\n清单文件：%6\n"
                                "备份来源序列号：%7")
                     .arg(serial, partition, image_text,
                          QString::number(static_cast<qulonglong>(fingerprint.size)),
                          text(fingerprint.sha256), path_text(verified.manifest),
                          text(verified.serial)));
  emit confirmationRequested(request);
}

void AppBackend::confirmPrepared() {
  if (busy_ || !pending_.has_value()) {
    return;
  }
  if (!demo_) {
    switch (pending_->kind) {
      case PendingKind::Flash:
        confirmLiveFlash();
        return;
      case PendingKind::Erase:
        confirmLiveErase();
        return;
      case PendingKind::Restore:
        confirmLiveRestore();
        return;
      case PendingKind::Reboot:
        confirmLiveReboot();
        return;
      case PendingKind::EnterFastboot:
        confirmLiveEnterFastboot();
        return;
    }
  }

  const PendingAction pending = *pending_;
  pending_.reset();
  QString title;
  QString message;
  QString log_line;
  switch (pending.kind) {
    case PendingKind::Flash:
      title = QStringLiteral("刷写完成");
      log_line = QStringLiteral("Flash completed: partition '%1' on device '%2' (image %3).")
                     .arg(text(pending.partition), text(pending.serial), path_text(pending.image));
      message = QStringLiteral("演示模式：已模拟将分区 '%1' 刷入设备 '%2'")
                    .arg(text(pending.partition), text(pending.serial));
      break;
    case PendingKind::Erase:
      title = QStringLiteral("擦除完成");
      log_line = QStringLiteral("Erase completed: partition '%1' on device '%2'.")
                     .arg(text(pending.partition), text(pending.serial));
      message = QStringLiteral("演示模式：已模拟擦除设备 '%1' 的分区 '%2'")
                    .arg(text(pending.serial), text(pending.partition));
      break;
    case PendingKind::Restore:
      title = QStringLiteral("恢复完成");
      log_line = QStringLiteral("Restore completed: partition '%1' on device '%2' (image %3).")
                     .arg(text(pending.partition), text(pending.serial),
                          path_text(pending.image));
      message = QStringLiteral("演示模式：已模拟将备份恢复到设备 '%1' 的分区 '%2'")
                    .arg(text(pending.serial), text(pending.partition));
      break;
    case PendingKind::Reboot:
      title = QStringLiteral("重启完成");
      log_line = QStringLiteral("Demo: simulated reboot to '%1'.")
                     .arg(text(domain::to_string(pending.reboot_target)));
      message =
          QStringLiteral("演示模式：已模拟重启到 %1").arg(reboot_label(pending.reboot_target));
      break;
    case PendingKind::EnterFastboot:
      title = QStringLiteral("Fastboot");
      log_line = QStringLiteral("Device '%1' reached 'fastboot' after 1 poll(s).")
                     .arg(text(pending.serial));
      message = QStringLiteral("演示模式：已模拟将设备 '%1' 切换到 Fastboot")
                    .arg(text(pending.serial));
      break;
  }
  runDemoAsync(QStringLiteral("正在执行演示操作…"), 900,
               [this, title, message, log_line] {
                 appendLog(log_line);
                 appendCompletionLog(title, message, QStringLiteral("success"));
               });
}

void AppBackend::confirmLiveFlash() {
  if (!pending_.has_value()) {
    return;
  }
  const PendingAction pending = *pending_;
  pending_.reset();
  const std::string token = services::flash_confirmation_token(
      pending.serial, pending.partition, pending.fingerprint);
  services::FlashRequest request;
  request.serial = pending.serial;
  request.partition = pending.partition;
  request.image = pending.image;
  request.confirmed = true;
  request.confirmation_token = token;
  const auto tools = tools_;
  const auto processes = operationProcesses();
  const QString partition = text(pending.partition);
  const QString serial = text(pending.serial);
  const QString image_text = path_text(pending.image);
  runAsync<core::Result<void>>(
      QStringLiteral("正在刷入镜像…"),
      [request, tools, processes] {
        services::FlashService service;
        return service.flash(request, tools, processes);
      },
      [this, partition, serial, image_text](core::Result<void> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("刷写失败"), result.error());
          return;
        }
        appendLog(QStringLiteral("Flash completed: partition '%1' on device '%2' (image %3).")
                      .arg(partition, serial, image_text));
        appendCompletionLog(QStringLiteral("刷写完成"),
                            QStringLiteral("已将镜像刷入设备 '%1' 的分区 '%2'")
                                .arg(serial, partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::confirmLiveErase() {
  if (!pending_.has_value()) {
    return;
  }
  const PendingAction pending = *pending_;
  pending_.reset();
  const std::string token =
      services::erase_confirmation_token(pending.serial, pending.partition);
  services::EraseRequest request;
  request.serial = pending.serial;
  request.partition = pending.partition;
  request.confirmed = true;
  request.confirmation_token = token;
  const auto tools = tools_;
  const auto processes = operationProcesses();
  const QString partition = text(pending.partition);
  const QString serial = text(pending.serial);
  runAsync<core::Result<void>>(
      QStringLiteral("正在擦除分区…"),
      [request, tools, processes] {
        services::FlashService service;
        return service.erase(request, tools, processes);
      },
      [this, partition, serial](core::Result<void> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("擦除失败"), result.error());
          return;
        }
        appendLog(QStringLiteral("Erase completed: partition '%1' on device '%2'.")
                      .arg(partition, serial));
        appendCompletionLog(QStringLiteral("擦除完成"),
                            QStringLiteral("已擦除设备 '%1' 的分区 '%2'").arg(serial, partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::confirmLiveRestore() {
  if (!pending_.has_value()) {
    return;
  }
  const PendingAction pending = *pending_;
  pending_.reset();
  const std::string token = services::flash_confirmation_token(
      pending.serial, pending.partition, pending.fingerprint);
  services::FlashRequest request;
  request.serial = pending.serial;
  request.partition = pending.partition;
  request.image = pending.image;
  request.confirmed = true;
  request.confirmation_token = token;
  const auto tools = tools_;
  const auto processes = operationProcesses();
  const QString partition = text(pending.partition);
  const QString serial = text(pending.serial);
  const QString image_text = path_text(pending.image);
  runAsync<core::Result<void>>(
      QStringLiteral("正在恢复备份…"),
      [request, tools, processes] {
        services::FlashService service;
        return service.flash(request, tools, processes);
      },
      [this, partition, serial, image_text](core::Result<void> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("恢复失败"), result.error());
          return;
        }
        appendLog(QStringLiteral("Restore completed: partition '%1' on device '%2' (image %3).")
                      .arg(partition, serial, image_text));
        appendCompletionLog(QStringLiteral("恢复完成"),
                            QStringLiteral("已将备份恢复到设备 '%1' 的分区 '%2'")
                                .arg(serial, partition),
                            QStringLiteral("success"));
      });
}

void AppBackend::confirmLiveReboot() {
  if (!pending_.has_value()) {
    return;
  }
  const PendingAction pending = *pending_;
  pending_.reset();
  services::RebootRequest request;
  request.serial = pending.serial;
  request.target = pending.reboot_target;
  request.confirmed = true;
  request.confirmation_token =
      services::reboot_confirmation_token(pending.serial, pending.reboot_target);
  const auto tools = tools_;
  const auto processes = operationProcesses();
  const QString serial = text(pending.serial);
  const QString label = reboot_label(pending.reboot_target);
  const QString target_token = text(domain::to_string(pending.reboot_target));
  const domain::RebootTarget target = pending.reboot_target;
  runAsync<core::Result<void>>(
      QStringLiteral("正在重启到 %1…").arg(label),
      [request, tools, processes] {
        services::RebootService service;
        return service.reboot(request, tools, processes);
      },
      [this, serial, label, target_token, target](core::Result<void> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("重启到 %1 失败").arg(label), result.error());
          if (smoke_auto_confirm_) {
            smoke_auto_confirm_ = false;
            finishSmoke();
          }
          return;
        }
        appendLog(QStringLiteral("Reboot completed: device '%1' to '%2'.")
                      .arg(serial, target_token));
        appendCompletionLog(QStringLiteral("重启完成"),
                            QStringLiteral("设备 '%1' 已重启到 %2").arg(serial, label),
                            QStringLiteral("success"));
        if (smoke_auto_confirm_) {
          if (target == domain::RebootTarget::System) {
            smokeRebootFastbootd();
          } else {
            smoke_auto_confirm_ = false;
            finishSmoke();
          }
        }
      },
      [this] {
        if (smoke_auto_confirm_) {
          smoke_auto_confirm_ = false;
          finishSmoke();
        }
      });
}

void AppBackend::confirmLiveEnterFastboot() {
  if (!pending_.has_value()) {
    return;
  }
  const PendingAction pending = *pending_;
  pending_.reset();
  const auto tools = tools_;
  const auto observe = observationProcess();
  const std::optional<std::string> serial =
      pending.serial.empty() ? std::nullopt : std::optional<std::string>(pending.serial);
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
      [this](core::Result<services::WaitResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("重启到 Fastboot 失败"), result.error());
          return;
        }
        const services::WaitResult& value = result.value();
        if (!value.devices.empty()) {
          adoptLiveDevices(value.devices, value.warnings, false);
        }
        appendWaitLog(value);
        if (value.reached) {
          appendCompletionLog(
              QStringLiteral("Fastboot"),
              QStringLiteral("设备 '%1' 已进入 Fastboot").arg(text(value.serial)),
              QStringLiteral("success"));
        } else {
          appendCompletionLog(
              QStringLiteral("Fastboot 超时"),
              QStringLiteral("设备 '%1' 未在 60 秒内进入 Fastboot").arg(text(value.serial)),
              QStringLiteral("warning"));
        }
      });
}

void AppBackend::cancelPrepared() {
  if (!pending_.has_value()) {
    return;
  }
  QString label;
  switch (pending_->kind) {
    case PendingKind::Flash:
      label = QStringLiteral("Flash");
      break;
    case PendingKind::Erase:
      label = QStringLiteral("Erase");
      break;
    case PendingKind::Restore:
      label = QStringLiteral("Restore");
      break;
    case PendingKind::Reboot:
      label = QStringLiteral("Reboot");
      break;
    case PendingKind::EnterFastboot:
      label = QStringLiteral("Fastboot");
      break;
  }
  appendLog(QStringLiteral("%1 cancelled.").arg(label));
  pending_.reset();
  emit confirmationCancelled();
}

void AppBackend::runBackup(const QString& partition, const QString& image) {
  if (busy_ || !started_) {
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
      [this](core::Result<services::BackupResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("备份失败"), result.error());
          return;
        }
        const services::BackupResult& value = result.value();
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
  if (busy_ || !started_) {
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
      [this](core::Result<services::VerifyResult> result) {
        if (!result.ok()) {
          emitFailure(QStringLiteral("校验失败"), result.error());
          return;
        }
        const services::VerifyResult& value = result.value();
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
  smoke_auto_confirm_ = true;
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
    smoke_auto_confirm_ = false;
    finishSmoke();
    return;
  }
  selectIndex(fastboot_index, false);
  smoke_auto_confirm_ = true;
  quickAction(QStringLiteral("fastbootd"));
}

}  // namespace ft::gui
