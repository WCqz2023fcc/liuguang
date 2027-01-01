#pragma once

#include <QFutureWatcher>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/sha256.h"
#include "ai/ai_device_book.h"
#include "ai/ai_diagnostics.h"
#include "ai/ai_prompt.h"
#include "ai/ai_recipe.h"
#include "domain/command.h"
#include "domain/device_info.h"
#include "domain/device_metrics.h"
#include "domain/device_state.h"
#include "domain/reboot.h"
#include "gui/ai_controller.h"
#include "gui/device_list_model.h"
#include "gui/device_snapshot_state.h"
#include "gui/notification_center.h"
#include "gui/toast_center.h"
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
  Q_PROPERTY(ft::gui::NotificationCenter* notifications READ notifications CONSTANT)
  Q_PROPERTY(ft::gui::ToastCenter* toasts READ toasts CONSTANT)
  Q_PROPERTY(ft::gui::AiController* ai READ ai CONSTANT)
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
  Q_PROPERTY(bool devicePending READ devicePending NOTIFY detailsChanged)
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
  Q_PROPERTY(QVariantList deviceBookRecords READ deviceBookRecords NOTIFY deviceBookChanged)
  Q_PROPERTY(QVariantList deviceBookDevices READ deviceBookDevices NOTIFY deviceBookChanged)
  Q_PROPERTY(QString lastDiagnosticsPath READ lastDiagnosticsPath NOTIFY diagnosticsChanged)
  Q_PROPERTY(QVariantList recipes READ recipes NOTIFY recipesChanged)
  Q_PROPERTY(QVariantMap recipeDetail READ recipeDetail NOTIFY recipeDetailChanged)
  Q_PROPERTY(bool recipeRecording READ recipeRecording NOTIFY recipeRecordingChanged)
  Q_PROPERTY(QVariantList recipeDraftSteps READ recipeDraftSteps NOTIFY recipeDraftChanged)
  Q_PROPERTY(QVariantMap recipeDraftDevice READ recipeDraftDevice NOTIFY recipeDraftChanged)
  Q_PROPERTY(QVariantMap recipeReplay READ recipeReplay NOTIFY recipeReplayChanged)
  Q_PROPERTY(QString recipeMessage READ recipeMessage NOTIFY recipeMessageChanged)
  Q_PROPERTY(bool recipeMessageError READ recipeMessageError NOTIFY recipeMessageChanged)
  Q_PROPERTY(QVariantList cloudShares READ cloudShares NOTIFY cloudChanged)
  Q_PROPERTY(bool cloudBusy READ cloudBusy NOTIFY cloudChanged)
  Q_PROPERTY(QString cloudMessage READ cloudMessage NOTIFY cloudChanged)
  Q_PROPERTY(bool cloudMessageError READ cloudMessageError NOTIFY cloudChanged)
  Q_PROPERTY(QString cloudLastShareCode READ cloudLastShareCode NOTIFY cloudChanged)
  Q_PROPERTY(QVariantMap cloudImport READ cloudImport NOTIFY cloudImportChanged)
  Q_PROPERTY(QVariantMap diagnosticReceipt READ diagnosticReceipt
                 NOTIFY diagnosticReceiptChanged)
  Q_PROPERTY(int devicePollIntervalMs READ devicePollIntervalMs
                 NOTIFY devicePollChanged)
  Q_PROPERTY(bool devicePollPaused READ devicePollPaused NOTIFY devicePollChanged)

 public:
  explicit AppBackend(QObject* parent = nullptr);
  ~AppBackend() override;

  [[nodiscard]] QString version() const;
  [[nodiscard]] QString qtVersion() const;
  [[nodiscard]] bool demo() const { return demo_; }
  [[nodiscard]] bool busy() const { return busy_; }
  [[nodiscard]] QString busyText() const { return busy_text_; }
  [[nodiscard]] NotificationCenter* notifications() const { return notifications_; }
  [[nodiscard]] ToastCenter* toasts() const { return toasts_; }
  [[nodiscard]] AiController* ai() const { return ai_; }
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
  [[nodiscard]] bool devicePending() const { return details_pending_; }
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
  [[nodiscard]] QVariantList deviceBookRecords() const { return device_book_records_; }
  [[nodiscard]] QVariantList deviceBookDevices() const { return device_book_devices_; }
  [[nodiscard]] QString lastDiagnosticsPath() const { return last_diagnostics_path_; }
  [[nodiscard]] QVariantList recipes() const { return recipes_; }
  [[nodiscard]] QVariantMap recipeDetail() const { return recipe_detail_; }
  [[nodiscard]] bool recipeRecording() const { return recipe_recording_; }
  [[nodiscard]] QVariantList recipeDraftSteps() const { return recipe_draft_steps_; }
  [[nodiscard]] QVariantMap recipeDraftDevice() const { return recipe_draft_device_; }
  [[nodiscard]] QVariantMap recipeReplay() const { return recipe_replay_; }
  [[nodiscard]] QString recipeMessage() const { return recipe_message_; }
  [[nodiscard]] bool recipeMessageError() const { return recipe_message_error_; }
  [[nodiscard]] QVariantList cloudShares() const { return cloud_shares_; }
  [[nodiscard]] bool cloudBusy() const;
  [[nodiscard]] QString cloudMessage() const { return cloud_message_; }
  [[nodiscard]] bool cloudMessageError() const { return cloud_message_error_; }
  [[nodiscard]] QString cloudLastShareCode() const { return cloud_last_share_code_; }
  [[nodiscard]] QVariantMap cloudImport() const { return cloud_import_; }
  [[nodiscard]] QVariantMap diagnosticReceipt() const { return diagnostic_receipt_; }
  [[nodiscard]] int devicePollIntervalMs() const;
  [[nodiscard]] bool devicePollPaused() const;

  // Called once by QML after the root object is created.
  Q_INVOKABLE void start(const QString& adb_path, const QString& fastboot_path, bool demo,
                         bool smoke);

  Q_INVOKABLE void refreshDevices();
  Q_INVOKABLE void selectDevice(const QString& serial);
  // Window activity drives adaptive device polling: active window 1s, visible
  // but inactive 4s, hidden/minimized paused. busy operations and recipe
  // replay/confirmation also pause polling.
  Q_INVOKABLE void setWindowActivity(bool active, bool visible);

  Q_INVOKABLE void readGetvar(const QString& variable);
  Q_INVOKABLE void waitForState(const QString& state, int timeout_seconds);
  Q_INVOKABLE void enterFastboot();
  Q_INVOKABLE void quickAction(const QString& action);

  Q_INVOKABLE void prepareFlash(const QString& partition, const QString& image);
  Q_INVOKABLE void prepareErase(const QString& partition);
  Q_INVOKABLE void prepareRestore(const QString& image);
  Q_INVOKABLE void runBackup(const QString& partition, const QString& image);
  Q_INVOKABLE void verifyBackup(const QString& image);

  // Converts a QML file URL (or a plain path) into a local filesystem path.
  Q_INVOKABLE QString localPath(const QString& value) const;

  // Opens one of the license files shipped with the release package. Source
  // builds fall back to the files under third_party/ and packaging/.
  Q_INVOKABLE void openLicense(const QString& file_name);

  // Local-first device history, flash recipes and failure diagnostics.
  Q_INVOKABLE void refreshDeviceBook();
  Q_INVOKABLE void exportDeviceBook(const QString& value);
  Q_INVOKABLE void importDeviceBook(const QString& value);
  Q_INVOKABLE void generateDiagnostics(const QString& trigger, const QString& tool,
                                      const QString& command, const QString& error);

  Q_INVOKABLE void refreshRecipes();
  Q_INVOKABLE void loadRecipe(const QString& id);
  Q_INVOKABLE void startRecipeRecording();
  Q_INVOKABLE void stopRecipeRecording();
  Q_INVOKABLE void discardRecipeDraft();
  Q_INVOKABLE void saveRecipeDraft(const QString& name, const QString& note,
                                   const QString& model, const QString& codename,
                                   const QString& build);
  Q_INVOKABLE void importRecipe(const QString& value);
  Q_INVOKABLE void exportRecipe(const QString& id, const QString& value);
  Q_INVOKABLE void prepareRecipeReplay(const QString& id);
  Q_INVOKABLE void startRecipeReplay();
  Q_INVOKABLE void cancelRecipeReplay();
  Q_INVOKABLE bool confirmRecipeReplay(const QString& request_id);
  Q_INVOKABLE void cancelRecipeReplayConfirmation(const QString& request_id);
  Q_INVOKABLE void selectRecipeReplayFile(int index, const QString& path);

  // Cloud sharing: recipes (RecipePage) and diagnostics bundles (archive page).
  Q_INVOKABLE void cloudUploadRecipe(const QString& id);
  Q_INVOKABLE void cloudRefreshShares();
  Q_INVOKABLE void cloudFetchRecipe(const QString& share_code);
  Q_INVOKABLE void cloudBindRecipeFile(const QString& sha256, const QString& value);
  Q_INVOKABLE void cloudImportRecipe();
  Q_INVOKABLE void cloudDeleteRecipe(const QString& share_code);
  Q_INVOKABLE void cloudUploadDiagnostics();
  Q_INVOKABLE void cloudDownloadDiagnostics(const QString& receipt_code,
                                            const QString& value);
  Q_INVOKABLE void clearCloudMessage();

  // Read-only snapshot used for AI context injection and local diagnostics.
  // Mode-specific fields are empty while a mode switch is being re-queried.
  [[nodiscard]] ft::ai::DeviceSnapshot currentDeviceSnapshot() const;

  // Executes one user-confirmed AI action. The action runs off the UI thread
  // and is also used directly by the GUI backend integration tests.
  void executeAiAction(const QString& tool, const QJsonObject& arguments,
                       const QJsonObject& context,
                       ft::gui::AiController::ToolCompletion completion);
  // Requests cancellation of an active AI action wait. The action finishes
  // with a Cancelled error and does not continue to preflight or write.
  void cancelAiAction();

 signals:
  void demoChanged();
  void busyChanged();
  void devicesChanged();
  void selectionChanged();
  void detailsChanged();
  void resourcesChanged();
  void logChanged();
  void initialLoadChanged();
  void deviceBookChanged();
  void diagnosticsChanged();
  void diagnosticsGenerated(const QString& path, const QString& message);
  void recipesChanged();
  void recipeDetailChanged();
  void recipeRecordingChanged();
  void recipeDraftChanged();
  void recipeReplayChanged();
  void recipeMessageChanged();
  void recipeConfirmationRequested(const QVariantMap& request);
  void recipeConfirmationDismissed();
  void cloudChanged();
  void cloudImportChanged();
  void diagnosticReceiptChanged();
  void devicePollChanged();
  void diagnosticsSuggested(const QString& trigger, const QString& tool,
                            const QString& command, const QString& error,
                            const QString& summary);

  void initialLoadCompleted();
  void smokeFinished();
  void errorOccurred(const QVariantMap& error);
  void completionMessage(const QString& title, const QString& message, const QString& tone);

 private:
  struct PendingRecipeConfirmation {
    QString id;
    QString serial;
  };

  struct ReplayAfterWait {
    services::DeviceWaitMode mode = services::DeviceWaitMode::Any;
    bool require_leave = false;
    std::string previous_state_token;
  };

  // Thread-safe handles passed to an AI action worker. Title/cancellable
  // updates are posted to the UI thread so the task capsule stays responsive.
  struct AsyncTaskControl {
    QString task_id;
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::function<void(const QString&)> set_title;
    std::function<void(bool)> set_cancellable;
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
                std::function<void()> failed = {}, bool show_progress = true) {
    if (busy_) {
      return;
    }
    QString task_id;
    if (show_progress) {
      task_id = beginTaskNotification(message);
      setBusy(true, message);
    }
    auto* watcher = new QFutureWatcher<T>(this);
    connect(watcher, &QFutureWatcher<T>::finished, this,
            [this, watcher, done = std::move(done), failed = std::move(failed),
             show_progress, task_id]() mutable {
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
              if (show_progress) {
                setBusy(false, {});
              }
              if (value.has_value()) {
                done(std::move(*value));
                if (show_progress) {
                  hideTaskNotificationIfRunning(task_id);
                }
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
              if (show_progress) {
                hideTaskNotificationIfRunning(task_id);
              }
            });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
  }

  template <typename T>
  void runAiActionAsync(const QString& message,
                        std::function<T(const AsyncTaskControl&)> work,
                        std::function<void(T)> done, std::function<void()> failed = {}) {
    if (busy_) {
      return;
    }
    const QString task_id = beginTaskNotification(message);
    setBusy(true, message);
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    ai_action_cancel_ = cancelled;
    auto control = std::make_shared<AsyncTaskControl>();
    control->task_id = task_id;
    control->cancelled = cancelled;
    control->set_title = [this, task_id](const QString& title) {
      QMetaObject::invokeMethod(
          this,
          [this, task_id, title] { notifications_->update(task_id, title, {}, -1); },
          Qt::QueuedConnection);
    };
    control->set_cancellable = [this, task_id](bool cancellable) {
      QMetaObject::invokeMethod(
          this,
          [this, task_id, cancellable] {
            notifications_->setCancellable(task_id, cancellable);
          },
          Qt::QueuedConnection);
    };
    auto* watcher = new QFutureWatcher<T>(this);
    connect(watcher, &QFutureWatcher<T>::finished, this,
            [this, watcher, done = std::move(done), failed = std::move(failed), task_id,
             cancelled]() mutable {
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
              if (ai_action_cancel_ == cancelled) {
                ai_action_cancel_.reset();
              }
              if (value.has_value()) {
                done(std::move(*value));
                hideTaskNotificationIfRunning(task_id);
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
              hideTaskNotificationIfRunning(task_id);
            });
    watcher->setFuture(QtConcurrent::run([work = std::move(work), control] {
      return work(*control);
    }));
  }

  void runDemoAsync(const QString& message, int delay_ms, std::function<void()> done);
  [[nodiscard]] QString beginTaskNotification(const QString& message);
  void hideTaskNotificationIfRunning(const QString& task_id);
  [[nodiscard]] QString recipeReplayNotificationTitle() const;
  [[nodiscard]] double recipeReplayNotificationProgress() const;
  [[nodiscard]] QString recipeReplayNotificationDetail(const QString& detail) const;
  void setBusy(bool busy, const QString& text);
  void appendLog(const QString& text);
  void appendErrorLog(const core::Error& error);
  void emitFailure(const QString& title, const core::Error& error,
                   bool offer_diagnostics = false);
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
  void fetchAdbData(bool finish_initial_load, bool background = false);
  [[nodiscard]] DeviceRecord recordForGroup(const domain::DeviceGroup& group);

  void fetchGetvar(const QString& variable, bool manual, bool finish_initial_load,
                   bool background = false);
  void pollDevices();
  void updateDevicePolling(bool immediate = false);
  void appendGetvarLog(const services::GetvarResult& result);
  void appendWaitLog(const services::WaitResult& result);
  void startSmoke();
  void smokeReadGetvar();
  void smokeWait();
  void smokeMetrics();
  void smokeDeviceInfo();
  void smokeRebootSystem();
  void smokeRebootFastbootd();

  void appendCompletionLog(const QString& title, const QString& message, const QString& tone);
  void toastWarning(const QString& title, const QString& message = {});
  void setDetailsPending(bool pending);
  void scheduleDetailsRefresh();
  [[nodiscard]] ft::ai::DeviceSnapshot aiDeviceSnapshot() const;
  [[nodiscard]] ft::ai::DeviceBookRecord makeBookRecord(
      const ft::ai::DeviceSnapshot& snapshot, const QString& action,
      const nlohmann::json& parameters, bool success, const QString& error,
      const QString& file = {}, const QString& sha256 = {},
      const QString& note = {}) const;
  void recordAction(const ft::ai::DeviceSnapshot& snapshot, const QString& action,
                    const nlohmann::json& parameters, bool success,
                    const QString& error, const QString& file = {},
                    const QString& sha256 = {}, const QString& note = {},
                    bool allow_recipe = true);
  void reloadDeviceBook();
  void reloadRecipes();
  void setRecipeMessage(const QString& message, bool error);
  void setCloudMessage(const QString& message, bool error);
  void handleShareOperationFinished(const QString& operation, bool ok,
                                    const QString& error, const QVariantMap& payload);
  void resetCloudImport();
  void startRecipeReplayStep();
  void waitForRecipeStepReady();
  void executeRecipeStep();
  void finishRecipeReplay(bool success, const QString& message);
  void cancelRecipeReplayInternal();
  void recomputeRecipeCheckSummary();
  [[nodiscard]] QVariantMap recipeReplayDeviceMap() const;
  [[nodiscard]] QVariantMap recipeConfirmationRequest(
      const QString& request_id) const;
  [[nodiscard]] bool recipeReplayBlocking() const {
    return recipe_replay_active_ || pending_recipe_confirm_.has_value();
  }
  [[nodiscard]] QVariantMap recipeReplayState() const;
  [[nodiscard]] QVariantList recipeStepVariants(
      const std::vector<ft::ai::RecipeStep>& steps) const;

  DeviceListModel* devices_ = nullptr;
  AiController* ai_ = nullptr;
  NotificationCenter* notifications_ = nullptr;
  ToastCenter* toasts_ = nullptr;
  int notification_sequence_ = 0;
  domain::ToolPaths tools_;
  bool started_ = false;
  bool demo_ = false;
  bool busy_ = false;
  bool smoke_ = false;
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
  QString remembered_serial_;
  bool selected_fastboot_ = false;
  bool selected_adb_ = false;
  bool details_pending_ = false;
  DeviceSnapshotTracker snapshot_tracker_;
  std::uint64_t mode_generation_ = 0;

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
  QVariantList device_book_records_;
  QVariantList device_book_devices_;
  QString last_diagnostics_path_;
  QVariantList recipes_;
  QVariantMap recipe_detail_;
  bool recipe_recording_ = false;
  QVariantList recipe_draft_steps_;
  QVariantMap recipe_draft_device_;
  QVariantMap recipe_replay_;
  QString recipe_message_;
  bool recipe_message_error_ = false;
  QVariantList cloud_shares_;
  QString cloud_message_;
  bool cloud_message_error_ = false;
  QString cloud_last_share_code_;
  std::string cloud_import_recipe_json_;
  QVariantMap cloud_import_;
  std::map<std::string, std::string> cloud_import_bindings_;
  QVariantMap diagnostic_receipt_;
  QString recipe_draft_model_;
  QString recipe_draft_codename_;
  QString recipe_draft_build_;
  std::vector<ft::ai::RecipeStep> recipe_draft_step_data_;
  std::vector<ft::ai::RecipeFile> recipe_draft_files_;
  std::optional<ft::ai::Recipe> recipe_replay_recipe_;
  ft::ai::RecipePlaybackCheck recipe_replay_check_;
  ft::ai::DeviceSnapshot recipe_replay_snapshot_;
  QString recipe_replay_serial_;
  int recipe_replay_index_ = 0;
  bool recipe_replay_prepared_ = false;
  bool recipe_replay_active_ = false;
  bool recipe_replay_finished_ = false;
  bool recipe_replay_failed_ = false;
  std::vector<std::string> recipe_replay_selected_paths_;
  std::optional<PendingRecipeConfirmation> pending_recipe_confirm_;
  std::optional<ReplayAfterWait> recipe_replay_after_wait_;
  std::shared_ptr<std::atomic<bool>> recipe_replay_cancel_;
  std::shared_ptr<std::atomic<bool>> ai_action_cancel_;
  bool recipe_replay_wait_in_flight_ = false;
  bool recipe_replay_cancel_requested_ = false;
  QTimer* device_poll_timer_ = nullptr;
  bool device_poll_in_flight_ = false;
  QString device_poll_last_error_;
  bool window_active_ = true;
  bool window_visible_ = true;
  std::uint64_t device_poll_epoch_ = 0;
};

}  // namespace ft::gui
