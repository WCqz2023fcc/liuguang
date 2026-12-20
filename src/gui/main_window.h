#pragma once

#include <QFutureWatcher>
#include <QMainWindow>
#include <QString>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "domain/command.h"
#include "services/device_service.h"

class QAction;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;

namespace ft::gui {

// Minimal Qt 6 Widgets front-end. Business rules stay in ft_core services; this
// class only collects input, runs operations off the UI thread and displays
// structured results/errors.
class MainWindow : public QMainWindow {
  Q_OBJECT

 public:
  explicit MainWindow(ft::domain::ToolPaths tools, QWidget* parent = nullptr);

  // Starts the initial device refresh.
  void start();
  // Mirrors log lines to stderr; used by the headless smoke test.
  void set_echo_log(bool echo);
  // Runs refresh -> getvar -> wait once and emits smoke_finished.
  void set_smoke(bool smoke);

 signals:
  void operation_finished();
  void smoke_finished();

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  void build_ui();
  void append_log(const QString& text);
  void append_error(const ft::core::Error& error);
  void set_busy(bool busy, const QString& message = {});
  void refresh_devices();
  void run_getvar();
  void run_wait();
  void flash_image();
  void erase_partition();
  void backup_partition();
  void verify_backup();
  void restore_backup();
  void populate_devices(const ft::services::DeviceList& list);
  [[nodiscard]] std::optional<std::string> selected_serial() const;
  void update_target_label();
  void advance_smoke();

  template <typename T>
  void run_async(const QString& message, std::function<T()> work,
                 std::function<void(T)> done) {
    if (busy_) {
      return;
    }
    set_busy(true, message);
    auto* watcher = new QFutureWatcher<T>(this);
    connect(watcher, &QFutureWatcher<T>::finished, this,
            [this, watcher, done = std::move(done)]() mutable {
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
              set_busy(false);
              if (value.has_value()) {
                done(std::move(*value));
              } else {
                append_log(QStringLiteral("Internal error: %1").arg(failure));
              }
              if (!busy_) {
                emit operation_finished();
              }
            });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
  }

  ft::domain::ToolPaths tools_;
  QTableWidget* table_ = nullptr;
  QLabel* target_label_ = nullptr;
  QLineEdit* getvar_edit_ = nullptr;
  QComboBox* wait_state_combo_ = nullptr;
  QSpinBox* wait_timeout_spin_ = nullptr;
  QPlainTextEdit* log_ = nullptr;
  std::vector<QAction*> actions_;
  bool busy_ = false;
  bool echo_log_ = false;
  bool smoke_ = false;
  int smoke_step_ = 0;
};

}  // namespace ft::gui
