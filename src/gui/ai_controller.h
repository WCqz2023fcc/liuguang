#pragma once

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

#include "ai/ai_events.h"
#include "ai/ai_paths.h"
#include "ai/ai_prompt.h"
#include "ai/ai_settings.h"

class QProcess;
class QNetworkAccessManager;
class QNetworkReply;
class QTcpServer;
class QTcpSocket;

namespace ft::gui {

class OfficialClient;

// Owns the BYOK settings, the local tool bridge and the DSH sidecar process.
// Every model turn runs through DSH; this class only mirrors events into the
// chat and serves Liuguang's whitelisted tool bridge.
class AiController : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
  Q_PROPERTY(bool configured READ configured NOTIFY stateChanged)
  Q_PROPERTY(bool runtimeReady READ runtimeReady NOTIFY runtimeChanged)
  Q_PROPERTY(bool canSend READ canSend NOTIFY stateChanged)
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
  Q_PROPERTY(QString baseUrl READ baseUrl NOTIFY settingsChanged)
  Q_PROPERTY(QString defaultBaseUrl READ defaultBaseUrl CONSTANT)
  Q_PROPERTY(QString model READ model NOTIFY settingsChanged)
  Q_PROPERTY(bool hasApiKey READ hasApiKey NOTIFY settingsChanged)
  Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
  Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
  Q_PROPERTY(QString runtimeMessage READ runtimeMessage NOTIFY runtimeChanged)
  Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)
  Q_PROPERTY(QString sessionId READ sessionId NOTIFY sessionChanged)
  Q_PROPERTY(bool promptPluginEnabled READ promptPluginEnabled NOTIFY settingsChanged)
  Q_PROPERTY(bool promptPluginForced READ promptPluginForced NOTIFY settingsChanged)
  Q_PROPERTY(QString apiSource READ apiSource NOTIFY settingsChanged)
  Q_PROPERTY(QString accessLevel READ accessLevel NOTIFY settingsChanged)
  Q_PROPERTY(QString accessLevelLabel READ accessLevelLabel NOTIFY settingsChanged)
  Q_PROPERTY(QString officialBaseUrl READ officialBaseUrl CONSTANT)
  Q_PROPERTY(QString officialDefaultModel READ officialDefaultModel CONSTANT)
  Q_PROPERTY(bool officialRegistered READ officialRegistered NOTIFY officialChanged)
  Q_PROPERTY(bool officialTokenInvalid READ officialTokenInvalid NOTIFY officialChanged)
  Q_PROPERTY(bool officialBusy READ officialBusy NOTIFY officialChanged)
  Q_PROPERTY(QString officialDeviceId READ officialDeviceId NOTIFY officialChanged)
  Q_PROPERTY(QString officialQuotaSummary READ officialQuotaSummary NOTIFY officialChanged)
  Q_PROPERTY(QString officialAccountSummary READ officialAccountSummary NOTIFY officialChanged)
  Q_PROPERTY(bool officialAccountBound READ officialAccountBound NOTIFY officialChanged)
  Q_PROPERTY(bool officialSendBlocked READ officialSendBlocked NOTIFY officialChanged)
  Q_PROPERTY(QString officialSendBlockReason READ officialSendBlockReason NOTIFY officialChanged)
  Q_PROPERTY(QString officialLoginPrompt READ officialLoginPrompt CONSTANT)
  Q_PROPERTY(QString officialRegistrationError READ officialRegistrationError
                 NOTIFY officialChanged)
  Q_PROPERTY(QString officialMeError READ officialMeError NOTIFY officialChanged)
  Q_PROPERTY(bool githubLoginActive READ githubLoginActive NOTIFY githubChanged)
  Q_PROPERTY(bool githubBusy READ githubBusy NOTIFY githubChanged)
  Q_PROPERTY(QString githubUserCode READ githubUserCode NOTIFY githubChanged)
  Q_PROPERTY(QString githubVerificationUri READ githubVerificationUri NOTIFY githubChanged)
  Q_PROPERTY(QString githubStatus READ githubStatus NOTIFY githubChanged)
  Q_PROPERTY(QString githubError READ githubError NOTIFY githubChanged)
  Q_PROPERTY(bool promptPluginActive READ promptPluginActive NOTIFY promptStateChanged)
  Q_PROPERTY(QString promptPluginStatus READ promptPluginStatus NOTIFY promptStateChanged)
  Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
  Q_PROPERTY(QVariantList models READ models NOTIFY modelsChanged)
  Q_PROPERTY(QStringList fetchedModels READ fetchedModels NOTIFY modelFetchChanged)
  Q_PROPERTY(bool fetchingModels READ fetchingModels NOTIFY modelFetchChanged)
  Q_PROPERTY(QString modelFetchMessage READ modelFetchMessage NOTIFY modelFetchChanged)
  Q_PROPERTY(bool modelFetchFailed READ modelFetchFailed NOTIFY modelFetchChanged)
  Q_PROPERTY(QVariantList attachments READ attachments NOTIFY attachmentsChanged)
  Q_PROPERTY(int importingAttachments READ importingAttachments NOTIFY attachmentsChanged)
  Q_PROPERTY(QVariantList taskSteps READ taskSteps NOTIFY taskStepsChanged)
  Q_PROPERTY(QVariantList dshPlugins READ dshPlugins NOTIFY pluginsChanged)
  Q_PROPERTY(QString pluginMessage READ pluginMessage NOTIFY pluginsChanged)
  Q_PROPERTY(bool pluginMessageError READ pluginMessageError NOTIFY pluginsChanged)

 public:
  using ToolCompletion = std::function<void(bool ok, const QJsonObject& result,
                                            const QString& error)>;
  using ActionExecutor =
      std::function<void(const QString& tool, const QJsonObject& arguments,
                         const QJsonObject& context, ToolCompletion completion)>;
  using LiveDeviceStateCompletion =
      std::function<void(bool ok, ft::ai::DeviceSnapshot snapshot, const QString& error)>;
  using LiveDeviceStateProvider =
      std::function<void(LiveDeviceStateCompletion completion)>;

  explicit AiController(QObject* parent = nullptr);
  ~AiController() override;

  void setDeviceSnapshotProvider(std::function<ft::ai::DeviceSnapshot()> provider);
  void setLiveDeviceStateProvider(LiveDeviceStateProvider provider);
  void setLogSink(std::function<void(const QString&)> sink);
  void setRecentLogsProvider(std::function<QStringList()> provider);
  void setActionExecutor(ActionExecutor executor);
  // Called when the user stops the current AI run, and when a run ends while
  // an action may still be executing, so an active mode wait can be cancelled.
  void setActionCanceller(std::function<void()> canceller);
  // Added by AppBackend so a recipe playback can prevent starting a new AI
  // task while it controls the selected device.
  void setOperationBlocker(std::function<bool()> blocker);

  [[nodiscard]] bool enabled() const { return settings_.enabled; }
  [[nodiscard]] bool configured() const;
  [[nodiscard]] bool runtimeReady() const;
  [[nodiscard]] bool canSend() const;
  [[nodiscard]] bool busy() const { return busy_; }
  [[nodiscard]] QString baseUrl() const;
  [[nodiscard]] QString defaultBaseUrl() const;
  [[nodiscard]] QString model() const;
  [[nodiscard]] bool hasApiKey() const { return has_api_key_; }
  [[nodiscard]] QVariantList messages() const;
  [[nodiscard]] QString dataDir() const;
  [[nodiscard]] QString runtimeMessage() const;
  [[nodiscard]] QString errorMessage() const { return error_message_; }
  [[nodiscard]] QString sessionId() const;
  [[nodiscard]] bool promptPluginEnabled() const {
    return ft::ai::effective_prompt_plugin_enabled(settings_);
  }
  [[nodiscard]] bool promptPluginForced() const { return ft::ai::prompt_plugin_forced(settings_); }
  [[nodiscard]] QString apiSource() const;
  [[nodiscard]] QString accessLevel() const;
  [[nodiscard]] QString accessLevelLabel() const;
  [[nodiscard]] QString officialBaseUrl() const;
  [[nodiscard]] QString officialDefaultModel() const;
  [[nodiscard]] bool officialRegistered() const;
  [[nodiscard]] bool officialTokenInvalid() const;
  [[nodiscard]] bool officialBusy() const;
  [[nodiscard]] QString officialDeviceId() const;
  [[nodiscard]] QString officialQuotaSummary() const;
  [[nodiscard]] QString officialAccountSummary() const;
  [[nodiscard]] bool officialAccountBound() const;
  [[nodiscard]] bool officialSendBlocked() const;
  [[nodiscard]] QString officialSendBlockReason() const;
  [[nodiscard]] QString officialLoginPrompt() const;
  [[nodiscard]] QString officialRegistrationError() const;
  [[nodiscard]] QString officialMeError() const;
  [[nodiscard]] bool githubLoginActive() const;
  [[nodiscard]] bool githubBusy() const;
  [[nodiscard]] QString githubUserCode() const;
  [[nodiscard]] QString githubVerificationUri() const;
  [[nodiscard]] QString githubStatus() const;
  [[nodiscard]] QString githubError() const;
  [[nodiscard]] bool promptPluginActive() const { return prompt_plugin_active_; }
  [[nodiscard]] QString promptPluginStatus() const;
  [[nodiscard]] QVariantList sessions() const { return sessions_; }
  [[nodiscard]] QVariantList models() const;
  [[nodiscard]] QStringList fetchedModels() const { return fetched_models_; }
  [[nodiscard]] bool fetchingModels() const { return fetching_models_; }
  [[nodiscard]] QString modelFetchMessage() const { return model_fetch_message_; }
  [[nodiscard]] bool modelFetchFailed() const { return model_fetch_failed_; }
  [[nodiscard]] QVariantList attachments() const { return attachments_; }
  [[nodiscard]] int importingAttachments() const {
    return static_cast<int>(importing_sources_.size());
  }
  [[nodiscard]] QVariantList taskSteps() const { return task_steps_; }
  [[nodiscard]] QVariantList dshPlugins() const { return plugins_; }
  [[nodiscard]] QString pluginMessage() const { return plugin_message_; }
  [[nodiscard]] bool pluginMessageError() const { return plugin_message_error_; }
  [[nodiscard]] const ft::ai::Paths& paths() const { return paths_; }
  [[nodiscard]] OfficialClient* officialClient() const { return official_; }

  Q_INVOKABLE void saveSettings(const QString& base_url, const QString& api_key,
                                const QString& model, bool enabled);
  Q_INVOKABLE void setApiSource(const QString& source);
  Q_INVOKABLE void setAccessLevel(const QString& level);
  Q_INVOKABLE void setPromptPluginEnabled(bool enabled);
  Q_INVOKABLE void refreshPlugins();
  Q_INVOKABLE void setPluginEnabled(const QString& name, bool enabled);
  Q_INVOKABLE void importPlugin(const QString& path);
  Q_INVOKABLE void refreshOfficial();
  Q_INVOKABLE void reregisterOfficialDevice();
  Q_INVOKABLE void startGithubLogin();
  Q_INVOKABLE void cancelGithubLogin();
  Q_INVOKABLE void unbindGithub();
  Q_INVOKABLE void sendMessage(const QString& text);
  Q_INVOKABLE void newConversation();
  Q_INVOKABLE void refreshSessions();
  Q_INVOKABLE void openSession(const QString& session_id);
  Q_INVOKABLE bool attachFile(const QString& value);
  // Registers the path returned by the native file dialog as a session
  // attachment without copying it into the AI workspace, so the absolute path
  // can be passed to liuguang_* tools immediately.
  Q_INVOKABLE bool attachFileReference(const QString& value);
  Q_INVOKABLE void removeAttachment(const QString& path);
  Q_INVOKABLE bool confirmAction(const QString& request_id);
  Q_INVOKABLE void cancelAction(const QString& request_id);
  Q_INVOKABLE void cancel();
  Q_INVOKABLE void refreshRuntime();
  Q_INVOKABLE void clearError();
  Q_INVOKABLE void fetchModels(const QString& base_url, const QString& api_key);
  Q_INVOKABLE QVariantList markdownBlocks(const QString& text) const;
  Q_INVOKABLE QString renderInlineMarkdown(const QString& text,
                                           const QColor& link_color,
                                           const QColor& code_background,
                                           const QColor& code_color) const;
  Q_INVOKABLE bool copyToClipboard(const QString& text) const;
  Q_INVOKABLE bool openExternalLink(const QString& url) const;
  // Last few package listings, used by the local diagnostics bundle.
  [[nodiscard]] QJsonArray recentPackages() const { return recent_packages_; }

 signals:
  void settingsChanged();
  void officialChanged();
  void githubChanged();
  void stateChanged();
  void runtimeChanged();
  void busyChanged();
  void messagesChanged();
  void errorChanged();
  void sessionChanged();
  void promptStateChanged();
  void sessionsChanged();
  void modelsChanged();
  void modelFetchChanged();
  void attachmentsChanged();
  void taskStepsChanged();
  void pluginsChanged();
  // Emitted when a tool call fails; Main shows a non-modal prompt to generate a
  // local diagnostics bundle. Empty tool means a runner-level failure.
  void diagnosticsSuggested(const QString& tool, const QString& command,
                            const QString& error, const QString& summary);
  void actionConfirmationRequested(const QVariantMap& request);
  void actionConfirmationDismissed();

 private:
  struct PendingAction {
    QString id;
    QString tool;
    QJsonObject arguments;
    QJsonObject context;
    QPointer<QTcpSocket> socket;
  };

  void set_error(const QString& message);
  void append_log(const QString& line);
  void write_tool_record(const QByteArray& line);
  [[nodiscard]] QString redact_text(const QString& input) const;
  void log_tool_event(const ft::ai::Event& event);

  [[nodiscard]] bool start_bridge();
  void stop_bridge();
  void handle_new_bridge_connection();
  void handle_bridge_ready_read(QTcpSocket* socket);
  void respond_bridge(QTcpSocket* socket, int status, const QByteArray& body);
  void respond_tool_success(QTcpSocket* socket, const QJsonObject& result);
  void respond_tool_error(QTcpSocket* socket, const QString& message);
  [[nodiscard]] bool validate_bridge_token(const QByteArray& value) const;
  [[nodiscard]] QVariantMap device_snapshot_map(const ft::ai::DeviceSnapshot& snapshot) const;
  [[nodiscard]] bool handle_read_tool(QTcpSocket* socket, const QString& tool,
                                      const QJsonObject& arguments);
  bool begin_action(QTcpSocket* socket, const QString& tool,
                    const QJsonObject& arguments);
  [[nodiscard]] std::optional<QString> resolve_allowed_path(const QString& value,
                                                             bool allow_directory) const;
  [[nodiscard]] bool is_inside_workspace(const QString& canonical) const;
  void add_attachment_item(const QString& path, const QString& name, qlonglong size,
                           bool directory, const QString& source_path = {});
  void clear_pending_action(bool dismiss_ui);
  void finish_pending_action(bool ok, const QJsonObject& result, const QString& error);
  void refresh_prompt_state();
  void reload_plugin_list();
  void set_plugin_message(const QString& message, bool error);
  void refresh_models();
  void cancel_model_fetch();
  QString apply_profile_and_prompt(const ft::ai::Settings& settings);
  void handle_official_registration(bool ok, const QString& error);
  void handle_official_models(bool ok, const QString& error);
  void handle_official_me(bool ok, const QString& error);
  void handle_official_state();
  void handle_github_changed();
  void reset_task_steps();
  void append_task_step(const QString& title, const QString& detail, const QString& status);
  void update_task_step(int index, const QString& detail, const QString& status);

  void start_process(const QString& prompt, const std::string& api_key);
  void process_stdout_line(const QByteArray& line);
  void process_stderr_buffer();
  void finalize_run(int exit_code, bool crashed, const QString& start_error = {});
  void clear_process_buffers();

  ft::ai::Paths paths_;
  ft::ai::Settings settings_;
  OfficialClient* official_ = nullptr;
  bool has_api_key_ = false;
  QString error_message_;
  bool busy_ = false;
  bool run_active_ = false;
  bool cancel_requested_ = false;
  QString current_api_key_;
  QString pending_task_;
  QByteArray stdout_buffer_;
  QByteArray stderr_buffer_;
  ft::ai::Conversation conversation_;
  bool prompt_plugin_active_ = false;
  QVariantList sessions_;
  QVariantList attachments_;
  QVariantList task_steps_;
  QVariantList plugins_;
  QString plugin_message_;
  bool plugin_message_error_ = false;
  QJsonArray recent_packages_;
  QHash<QString, int> task_tool_steps_;
  int task_confirmation_step_ = -1;
  int task_model_step_ = -1;
  int task_answer_step_ = -1;
  QSet<QString> approved_paths_;
  QSet<QString> importing_sources_;
  QHash<QString, QString> imported_paths_;
  std::optional<PendingAction> pending_action_;

  std::function<QStringList()> recent_logs_provider_;
  ActionExecutor action_executor_;
  std::function<void()> action_canceller_;
  std::function<bool()> operation_blocker_;

  std::function<ft::ai::DeviceSnapshot()> snapshot_provider_;
  LiveDeviceStateProvider live_device_state_provider_;
  std::function<void(const QString&)> log_sink_;

  QProcess* process_ = nullptr;
  QTcpServer* bridge_ = nullptr;
  QNetworkAccessManager* network_ = nullptr;
  QPointer<QNetworkReply> model_reply_;
  QStringList fetched_models_;
  QString model_fetch_message_;
  QString model_fetch_url_;
  QString model_fetch_key_;
  bool fetching_models_ = false;
  bool model_fetch_failed_ = false;
  quint64 model_fetch_generation_ = 0;
  QString bridge_token_;
  QHash<QTcpSocket*, QByteArray> bridge_buffers_;
};

}  // namespace ft::gui
