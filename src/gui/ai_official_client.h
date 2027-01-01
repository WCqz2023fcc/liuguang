#pragma once

#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>

#include "ai/ai_official.h"
#include "ai/ai_paths.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace ft::gui {

// HTTP client for the official quota API. It owns device registration, the
// owner-only device token file, quota/model reads and the GitHub Device Flow
// state machine. The controller only mirrors its state into QML properties.
class OfficialClient : public QObject {
  Q_OBJECT

 public:
  explicit OfficialClient(const ft::ai::Paths& paths, QString base_url = {},
                          QObject* parent = nullptr);
  ~OfficialClient() override;

  [[nodiscard]] QString baseUrl() const { return base_url_; }
  [[nodiscard]] bool hasToken() const { return !token_.isEmpty(); }
  [[nodiscard]] QString token() const { return token_; }
  [[nodiscard]] QString deviceId() const { return device_id_; }
  [[nodiscard]] bool tokenInvalid() const { return token_invalid_; }
  [[nodiscard]] bool registering() const { return registering_; }
  [[nodiscard]] bool fetchingModels() const { return fetching_models_; }
  [[nodiscard]] bool fetchingMe() const { return fetching_me_; }
  [[nodiscard]] bool busy() const {
    return registering_ || fetching_models_ || fetching_me_ || github_busy_;
  }
  [[nodiscard]] QStringList models() const { return models_; }
  [[nodiscard]] QString modelsError() const { return models_error_; }
  [[nodiscard]] bool hasMe() const { return has_me_; }
  [[nodiscard]] const ft::ai::MeInfo& me() const { return me_; }
  [[nodiscard]] QString meError() const { return me_error_; }
  [[nodiscard]] QString registrationError() const { return registration_error_; }
  [[nodiscard]] bool githubActive() const { return github_active_; }
  [[nodiscard]] bool githubBusy() const { return github_busy_; }
  [[nodiscard]] QString githubUserCode() const { return github_user_code_; }
  [[nodiscard]] QString githubVerificationUri() const { return github_verification_uri_; }
  [[nodiscard]] QString githubStatus() const { return github_status_; }
  [[nodiscard]] QString githubError() const { return github_error_; }
  [[nodiscard]] bool shareBusy() const { return share_busy_; }
  [[nodiscard]] QString shareOperation() const { return share_operation_; }

 public slots:
  void refreshAll();
  void ensureRegistered();
  void fetchModels();
  void fetchMe();
  void reregister();
  void startGithubLogin();
  void cancelGithubLogin();
  void unbindGithub();
  void markTokenInvalid(const QString& message = {});
  // Cloud sharing. Upload/list/delete need a registered device token whose
  // GitHub account is bound; fetching by share code or receipt code needs no
  // auth. Operations are serialized; a missing device token is registered
  // on demand before the request is sent.
  void uploadRecipeShare(const QString& recipe_json);
  void listRecipeShares();
  void fetchSharedRecipe(const QString& share_code);
  void deleteRecipeShare(const QString& share_code);
  void uploadDiagnosticShare(const QString& zip_path);
  void fetchDiagnosticShare(const QString& receipt_code, const QString& save_path);

 signals:
  void stateChanged();
  void registrationFinished(bool ok, const QString& error);
  void modelsFinished(bool ok, const QString& error);
  void meFinished(bool ok, const QString& error);
  void githubChanged();
  // operation is one of upload_recipe, list_recipes, fetch_recipe,
  // delete_recipe, upload_diagnostics, fetch_diagnostics.
  void shareOperationFinished(const QString& operation, bool ok, const QString& error,
                              const QVariantMap& payload);

 private:
  [[nodiscard]] QNetworkRequest make_request(const QString& url, bool authorized) const;
  [[nodiscard]] QNetworkRequest make_share_request(
      const QString& url, bool authorized, const QByteArray& content_type) const;
  [[nodiscard]] QString endpoint(std::string_view path) const;
  [[nodiscard]] QString reply_error(QNetworkReply* reply, int status,
                                    const QByteArray& body);
  void arm_timeout(QNetworkReply* reply, int timeout_ms);
  void abort_reply(QPointer<QNetworkReply>& reply);
  void abort_github_reply();
  void start_pending();
  void start_registration();
  void request_models();
  void request_me();
  void request_github_start();
  void request_github_poll();
  void request_github_unbind();
  void schedule_github_poll();
  void fail_pending_after_registration_error(const QString& error);
  void clear_github_flow();
  void begin_share_operation(const QString& operation, const QString& arg,
                             const QString& save_path);
  void dispatch_share_request();
  void finish_share(bool ok, const QString& error, const QVariantMap& payload);

  ft::ai::Paths paths_;
  QString base_url_;
  QString token_;
  QString device_id_;
  bool token_invalid_ = false;

  QNetworkAccessManager* network_ = nullptr;
  QPointer<QNetworkReply> register_reply_;
  QPointer<QNetworkReply> models_reply_;
  QPointer<QNetworkReply> me_reply_;
  QPointer<QNetworkReply> github_reply_;

  bool registering_ = false;
  bool fetching_models_ = false;
  bool fetching_me_ = false;
  bool want_models_ = false;
  bool want_me_ = false;
  bool want_github_ = false;

  QString registration_error_;
  QString models_error_;
  QStringList models_;
  QString me_error_;
  bool has_me_ = false;
  ft::ai::MeInfo me_;

  bool github_active_ = false;
  bool github_busy_ = false;
  long long github_retry_after_seconds_ = 5;
  quint64 github_poll_generation_ = 0;
  QString github_flow_id_;
  QString github_user_code_;
  QString github_verification_uri_;
  QString github_status_;
  QString github_error_;

  QPointer<QNetworkReply> share_reply_;
  bool share_busy_ = false;
  QString share_operation_;
  bool want_share_ = false;
  QString pending_share_operation_;
  QString pending_share_arg_;
  QString pending_share_save_path_;
  QByteArray pending_share_body_;
};

}  // namespace ft::gui
