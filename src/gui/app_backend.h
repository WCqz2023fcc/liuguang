#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "core/sha256.h"
#include "domain/command.h"
#include "domain/device_info.h"
#include "domain/device_metrics.h"
#include "domain/device_state.h"
#include "domain/reboot.h"
#include "gui/device_list_model.h"
#include "services/backup_service.h"
#include "services/device_info_service.h"
#include "services/device_service.h"
#include "services/flash_service.h"
#include "services/reboot_service.h"

namespace ft::gui {

// QML-facing facade around ft_core services. Registered with qmlRegisterType
// from main.cpp; QML instantiates it and calls only these invokables. All
// adb/fastboot and filesystem work happens off the UI thread; the QML layer
// never spawns a process or resolves a device itself.
class AppBackend : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString version READ version CONSTANT)
  Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
  Q_PROPERTY(bool demo READ demo NOTIFY demoChanged)
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
  Q_PROPERTY(QString busyText READ busyText NOTIFY busyChanged)
  Q_PROPERTY(ft::gui::DeviceListModel* devices READ devices CONSTANT)
  Q_PROPERTY(int deviceCount READ deviceCount NOTIFY devicesChanged)
  Q_PROPERTY(int selectedIndex READ selectedIndex NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedSerial READ selectedSerial NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedModel READ selectedModel NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedCodename READ selectedCodename NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedStateLabel READ selectedStateLabel NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedTone READ selectedTone NOTIFY selectionChanged)
  Q_PROPERTY(bool hasDevice READ hasDevice NOTIFY selectionChanged)
  Q_PROPERTY(bool selectedIsFastboot READ selectedIsFastboot NOTIFY selectionChanged)
  Q_PROPERTY(QString connectionText READ connectionText NOTIFY selectionChanged)
  Q_PROPERTY(QString connectionTone READ connectionTone NOTIFY selectionChanged)
  Q_PROPERTY(QVariantList leftDetails READ leftDetails NOTIFY detailsChanged)
  Q_PROPERTY(QVariantList rightDetails READ rightDetails NOTIFY detailsChanged)
  Q_PROPERTY(bool storageAvailable READ storageAvailable NOTIFY resourcesChanged)
  Q_PROPERTY(bool memoryAvailable READ memoryAvailable NOTIFY resourcesChanged)
  Q_PROPERTY(bool batteryAvailable READ batteryAvailable NOTIFY resourcesChanged)
  Q_PROPERTY(bool cpuAvailable READ cpuAvailable NOTIFY resourcesChanged)
  Q_PROPERTY(QString resourceCaption READ resourceCaption NOTIFY resourcesChanged)
  Q_PROPERTY(QString resourceHint READ resourceHint NOTIFY resourcesChanged)
  Q_PROPERTY(int storagePercent READ storagePercent NOTIFY resourcesChanged)
  Q_PROPERTY(QString storageDetail READ storageDetail NOTIFY resourcesChanged)
  Q_PROPERTY(int memoryPercent READ memoryPercent NOTIFY resourcesChanged)
  Q_PROPERTY(QString memoryDetail READ memoryDetail NOTIFY resourcesChanged)
  Q_PROPERTY(int batteryPercent READ batteryPercent NOTIFY resourcesChanged)
  Q_PROPERTY(QString batteryDetail READ batteryDetail NOTIFY resourcesChanged)
  Q_PROPERTY(QVariantList cpuFrequencies READ cpuFrequencies NOTIFY resourcesChanged)
  Q_PROPERTY(QString logText READ logText NOTIFY logChanged)
  Q_PROPERTY(bool initialLoadFinished READ initialLoadFinished NOTIFY initialLoadChanged)

 public:
  explicit AppBackend(QObject* parent = nullptr);
  ~AppBackend() override;

  [[nodiscard]] QString version() const;
  [[nodiscard]] QString qtVersion() const;
  [[nodiscard]] bool demo() const { return demo_; }
  [[nodiscard]] bool busy() const { return busy_; }
  [[nodiscard]] QString busyText() const { return busy_text_; }
  [[nodiscard]] DeviceListModel* devices() const { return devices_; }
  [[nodiscard]] int deviceCount() const;
  [[nodiscard]] int selectedIndex() const { return selected_index_; }
  [[nodiscard]] QString selectedSerial() const { return selected_serial_; }
  [[nodiscard]] QString selectedModel() const;
  [[nodiscard]] QString selectedCodename() const;
  [[nodiscard]] QString selectedStateLabel() const;
  [[nodiscard]] QString selectedTone() const;
  [[nodiscard]] bool hasDevice() const { return selected_index_ >= 0; }
  [[nodiscard]] bool selectedIsFastboot() const;
  [[nodiscard]] QString connectionText() const;
  [[nodiscard]] QString connectionTone() const;
  [[nodiscard]] QVariantList leftDetails() const { return left_details_; }
  [[nodiscard]] QVariantList rightDetails() const { return right_details_; }
  [[nodiscard]] bool storageAvailable() const { return storage_available_; }
  [[nodiscard]] bool memoryAvailable() const { return memory_available_; }
  [[nodiscard]] bool batteryAvailable() const { return battery_available_; }
  [[nodiscard]] bool cpuAvailable() const { return cpu_available_; }
  [[nodiscard]] QString resourceCaption() const { return resource_caption_; }
  [[nodiscard]] QString resourceHint() const { return resource_hint_; }
  [[nodiscard]] int storagePercent() const { return storage_percent_; }
  [[nodiscard]] QString storageDetail() const { return storage_detail_; }
  [[nodiscard]] int memoryPercent() const { return memory_percent_; }
  [[nodiscard]] QString memoryDetail() const { return memory_detail_; }
  [[nodiscard]] int batteryPercent() const { return battery_percent_; }
  [[nodiscard]] QString batteryDetail() const { return battery_detail_; }
  [[nodiscard]] QVariantList cpuFrequencies() const { return cpu_frequencies_; }
  [[nodiscard]] QString logText() const { return log_text_; }
  [[nodiscard]] bool initialLoadFinished() const { return initial_load_finished_; }

  // Called once by QML after the root object is created.
  Q_INVOKABLE void start(const QString& adb_path, const QString& fastboot_path, bool demo,
                         bool smoke);

  Q_INVOKABLE void refreshDevices();
  Q_INVOKABLE void selectDevice(const QString& serial);

  Q_INVOKABLE void readGetvar(const QString& variable);
  Q_INVOKABLE void waitForState(const QString& state, int timeout_seconds);
  Q_INVOKABLE void enterFastboot();
  Q_INVOKABLE void quickAction(const QString& action);

  Q_INVOKABLE void prepareFlash(const QString& partition, const QString& image);
  Q_INVOKABLE void prepareErase(const QString& partition);
  Q_INVOKABLE void prepareRestore(const QString& image);
  Q_INVOKABLE void confirmPrepared();
  Q_INVOKABLE void cancelPrepared();
  Q_INVOKABLE void runBackup(const QString& partition, const QString& image);
  Q_INVOKABLE void verifyBackup(const QString& image);

  // Converts a QML file URL (or a plain path) into a local filesystem path.
  Q_INVOKABLE QString localPath(const QString& value) const;

  // Opens one of the license files shipped with the release package. Source
  // builds fall back to the files under third_party/ and packaging/.
  Q_INVOKABLE void openLicense(const QString& file_name);

 signals:
  void demoChanged();
  void busyChanged();
  void devicesChanged();
  void selectionChanged();
  void detailsChanged();
  void resourcesChanged();
  void logChanged();
  void initialLoadChanged();

  void initialLoadCompleted();
  void smokeFinished();
  void errorOccurred(const QVariantMap& error);
  void confirmationRequested(const QVariantMap& request);
  void confirmationCancelled();
  void completionMessage(const QString& title, const QString& message, const QString& tone);

 private:
  enum class PendingKind { Flash, Erase, Restore, Reboot, EnterFastboot };

  struct PendingAction {
    PendingKind kind = PendingKind::Flash;
    std::string serial;
    std::string partition;
    std::filesystem::path image;
    core::FileFingerprint fingerprint;
    bool has_fingerprint = false;
    std::string risk_note;
    domain::RebootTarget reboot_target = domain::RebootTarget::System;
  };

  struct DemoDevice {
    QString serial;
    QString model;
    QString codename;
    QString state_token;
    QString state_label;
    QString tone;
    bool fastboot = false;
    QVariantList left_details;
    QVariantList right_details;
  };

  template <typename T>
  void runAsync(const QString& message, std::function<T()> work, std::function<void(T)> done,
                std::function<void()> failed = {}) {
    if (busy_) {
      return;
    }
    setBusy(true, message);
    auto* watcher = new QFutureWatcher<T>(this);
    connect(watcher, &QFutureWatcher<T>::finished, this,
            [this, watcher, done = std::move(done), failed = std::move(failed)]() mutable {
              std::optional<T> value;
              QString failure;
              try {
                value.emplace(watcher->result());
              } catch (const std::exception& error) {
                failure = QString::fromUtf8(error.what());
              } catch (...) {
                failure = QStringLiteral("unknown exception");
              }
              watcher->deleteLater();
              setBusy(false, {});
              if (value.has_value()) {
                done(std::move(*value));
                return;
              }
              const core::Error error{core::ErrorCode::Internal,
                                      "background operation failed: " +
                                          failure.toUtf8().toStdString(),
                                      "retry the operation; if it keeps failing, report the log"};
              emitFailure(QStringLiteral("内部错误"), error);
              if (failed) {
                failed();
              }
            });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
  }

  void runDemoAsync(const QString& message, int delay_ms, std::function<void()> done);
  void setBusy(bool busy, const QString& text);
  void appendLog(const QString& text);
  void appendErrorLog(const core::Error& error);
  void emitFailure(const QString& title, const core::Error& error);
  void emitUsageFailure(const QString& title, const QString& message, const QString& hint);
  void finishInitialLoad();
  void finishSmoke();

  [[nodiscard]] platform::ProcessOptions observationProcess() const;
  [[nodiscard]] services::OperationProcessOptions operationProcesses() const;
  [[nodiscard]] std::optional<std::string> selectedSerialBytes() const;
  [[nodiscard]] domain::ToolPaths toolsSnapshot() const { return tools_; }
  [[nodiscard]] QString valueFromGetvar(const std::initializer_list<const char*>& keys) const;
  [[nodiscard]] QString propertyFromSelected(const char* key) const;

  void adoptLiveDevices(std::vector<domain::DeviceGroup> groups,
                        const std::vector<std::string>& warnings, bool log_summary);
  void adoptDemoDevices();
  void selectIndex(int index, bool allow_auto_details);
  void rebuildDetails();
  void rebuildDemoResources();
  void setMetricsUnavailable(const QString& caption, const QString& hint,
                             const QString& detail);
  void setMetricsPending();
  void updateMetricsForSelectionState();
  void applyMetrics(const domain::DeviceMetrics& metrics);
  void fetchAdbData(bool finish_initial_load);
  [[nodiscard]] DeviceRecord recordForGroup(const domain::DeviceGroup& group) const;

  void fetchGetvar(const QString& variable, bool manual, bool finish_initial_load);
  void appendGetvarLog(const services::GetvarResult& result);
  void appendWaitLog(const services::WaitResult& result);
  void startSmoke();
  void smokeReadGetvar();
  void smokeWait();
  void smokeMetrics();
  void smokeDeviceInfo();
  void smokeRebootSystem();
  void smokeRebootFastbootd();

  void beginFlashConfirmation(const services::PreparedOperation& prepared,
                              const std::filesystem::path& image_path, const QString& partition);
  void beginEraseConfirmation(const services::PreparedOperation& prepared,
                              const QString& partition);
  void beginRestoreConfirmation(const services::VerifyResult& verified,
                                const services::PreparedOperation& prepared,
                                const std::filesystem::path& image_path);
  void beginRebootConfirmation(const services::PreparedReboot& prepared,
                               domain::RebootTarget target);
  void confirmLiveFlash();
  void confirmLiveErase();
  void confirmLiveRestore();
  void confirmLiveReboot();
  void confirmLiveEnterFastboot();
  void appendCompletionLog(const QString& title, const QString& message, const QString& tone);

  DeviceListModel* devices_ = nullptr;
  domain::ToolPaths tools_;
  bool started_ = false;
  bool demo_ = false;
  bool busy_ = false;
  bool smoke_ = false;
  bool smoke_auto_confirm_ = false;
  bool echo_log_ = false;
  bool initial_load_finished_ = false;
  bool smoke_finished_ = false;
  QString busy_text_;

  std::vector<domain::DeviceGroup> groups_;
  std::vector<DemoDevice> demo_devices_;
  std::optional<domain::DeviceGroup> selected_group_;
  int selected_index_ = -1;
  QString selected_serial_;
  QString selected_model_;
  QString selected_codename_;
  QString selected_state_label_;
  QString selected_tone_;
  bool selected_fastboot_ = false;
  bool selected_adb_ = false;

  QString getvar_serial_;
  std::vector<domain::GetvarEntry> getvar_entries_;
  QString adb_info_serial_;
  std::optional<domain::DeviceInfo> adb_info_;
  QVariantList left_details_;
  QVariantList right_details_;

  bool storage_available_ = false;
  bool memory_available_ = false;
  bool battery_available_ = false;
  bool cpu_available_ = false;
  QString resource_caption_;
  QString resource_hint_;
  int storage_percent_ = 0;
  QString storage_detail_;
  int memory_percent_ = 0;
  QString memory_detail_;
  int battery_percent_ = 0;
  QString battery_detail_;
  QVariantList cpu_frequencies_;

  QStringList log_lines_;
  QString log_text_;
  std::optional<PendingAction> pending_;
};

}  // namespace ft::gui
