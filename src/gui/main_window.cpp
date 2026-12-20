#include "gui/main_window.h"

#include <QAbstractItemView>
#include <QAction>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.h"
#include "gui/confirm_dialog.h"
#include "platform/host.h"
#include "platform/process.h"
#include "services/backup_service.h"
#include "services/device_service.h"
#include "services/flash_service.h"
#include "services/operation_process.h"

namespace ft::gui {
namespace {

QString utf8(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

std::string utf8_bytes(const QString& text) {
  return text.toUtf8().toStdString();
}

QString path_text(const std::filesystem::path& path) {
  return utf8(platform::path_to_utf8(path));
}

std::filesystem::path path_from_text(const QString& text) {
  return platform::path_from_utf8(utf8_bytes(text));
}

platform::ProcessOptions observation_process() {
  platform::ProcessOptions options;
  options.timeout = std::chrono::seconds(10);
  return options;
}

services::OperationProcessOptions operation_processes() {
  services::OperationProcessOptions processes;
  processes.observe = observation_process();
  // Never cut off an in-progress flash/erase/backup because of a short timeout.
  processes.execute.timeout = std::chrono::milliseconds::zero();
  return processes;
}

QString event_states(const domain::DeviceGroup& group) {
  QStringList states;
  for (const domain::Device& observation : group.observations) {
    states << QStringLiteral("%1:%2")
                  .arg(utf8(domain::to_string(observation.transport)),
                       utf8(domain::to_string(observation.state)));
  }
  return states.join(QStringLiteral(", "));
}

struct RestorePreparation {
  bool ok = false;
  core::Error error;
  services::VerifyResult verified;
  services::PreparedOperation prepared;
};

}  // namespace

MainWindow::MainWindow(domain::ToolPaths tools, QWidget* parent)
    : QMainWindow(parent), tools_(std::move(tools)) {
  setWindowTitle(QStringLiteral("ft — Android Flashing Tool"));
  resize(1000, 760);
  build_ui();

  append_log(QStringLiteral("adb: %1").arg(utf8(tools_.adb)));
  append_log(QStringLiteral("fastboot: %1").arg(utf8(tools_.fastboot)));
}

void MainWindow::start() { refresh_devices(); }

void MainWindow::set_echo_log(bool echo) { echo_log_ = echo; }

void MainWindow::set_smoke(bool smoke) {
  smoke_ = smoke;
  smoke_step_ = 0;
}

void MainWindow::advance_smoke() {
  if (!smoke_) {
    return;
  }
  ++smoke_step_;
  if (smoke_step_ == 1) {
    bool selected = false;
    for (int row = 0; row < table_->rowCount(); ++row) {
      const QTableWidgetItem* state = table_->item(row, 1);
      if (state != nullptr && state->text() == QStringLiteral("fastboot")) {
        table_->selectRow(row);
        selected = true;
        break;
      }
    }
    if (!selected) {
      append_log(QStringLiteral("Smoke: no fastboot device found."));
    }
    run_getvar();
    return;
  }
  if (smoke_step_ == 2) {
    wait_state_combo_->setCurrentText(QStringLiteral("fastboot"));
    wait_timeout_spin_->setValue(5);
    run_wait();
    return;
  }
  emit smoke_finished();
}

void MainWindow::build_ui() {
  auto* central = new QWidget(this);
  auto* layout = new QVBoxLayout(central);

  target_label_ = new QLabel(QStringLiteral("Target: auto (single fastboot device)"), central);
  layout->addWidget(target_label_);

  table_ = new QTableWidget(0, 4, central);
  table_->setHorizontalHeaderLabels(
      {QStringLiteral("Serial"), QStringLiteral("State"), QStringLiteral("Transports"),
       QStringLiteral("Details")});
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setSelectionMode(QAbstractItemView::SingleSelection);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setAlternatingRowColors(true);
  table_->verticalHeader()->setVisible(false);
  table_->horizontalHeader()->setStretchLastSection(true);
  layout->addWidget(table_, 2);

  auto* controls = new QGroupBox(QStringLiteral("Query"), central);
  auto* controls_layout = new QHBoxLayout(controls);
  controls_layout->addWidget(new QLabel(QStringLiteral("Getvar variable:"), controls));
  getvar_edit_ = new QLineEdit(QStringLiteral("all"), controls);
  getvar_edit_->setMaximumWidth(220);
  controls_layout->addWidget(getvar_edit_);

  controls_layout->addSpacing(24);
  controls_layout->addWidget(new QLabel(QStringLiteral("Wait state:"), controls));
  wait_state_combo_ = new QComboBox(controls);
  for (const char* state :
       {"device", "fastboot", "recovery", "sideload", "offline", "unauthorized", "authorizing",
        "host"}) {
    wait_state_combo_->addItem(QString::fromLatin1(state));
  }
  controls_layout->addWidget(wait_state_combo_);
  controls_layout->addWidget(new QLabel(QStringLiteral("Timeout:"), controls));
  wait_timeout_spin_ = new QSpinBox(controls);
  wait_timeout_spin_->setRange(0, 30 * 24 * 60 * 60);
  wait_timeout_spin_->setValue(60);
  wait_timeout_spin_->setSuffix(QStringLiteral(" s"));
  wait_timeout_spin_->setToolTip(QStringLiteral("0 means wait forever"));
  controls_layout->addWidget(wait_timeout_spin_);
  controls_layout->addStretch();
  layout->addWidget(controls);

  layout->addWidget(new QLabel(QStringLiteral("Log"), central));
  log_ = new QPlainTextEdit(central);
  log_->setReadOnly(true);
  layout->addWidget(log_, 1);

  setCentralWidget(central);

  auto* refresh = new QAction(QStringLiteral("Refresh devices"), this);
  refresh->setShortcut(QKeySequence(Qt::Key_F5));
  connect(refresh, &QAction::triggered, this, &MainWindow::refresh_devices);
  auto* getvar = new QAction(QStringLiteral("Getvar..."), this);
  connect(getvar, &QAction::triggered, this, &MainWindow::run_getvar);
  auto* wait = new QAction(QStringLiteral("Wait for state"), this);
  connect(wait, &QAction::triggered, this, &MainWindow::run_wait);
  auto* flash = new QAction(QStringLiteral("Flash image..."), this);
  connect(flash, &QAction::triggered, this, &MainWindow::flash_image);
  auto* erase = new QAction(QStringLiteral("Erase partition..."), this);
  connect(erase, &QAction::triggered, this, &MainWindow::erase_partition);
  auto* backup = new QAction(QStringLiteral("Backup partition..."), this);
  connect(backup, &QAction::triggered, this, &MainWindow::backup_partition);
  auto* verify = new QAction(QStringLiteral("Verify backup..."), this);
  connect(verify, &QAction::triggered, this, &MainWindow::verify_backup);
  auto* restore = new QAction(QStringLiteral("Restore backup..."), this);
  connect(restore, &QAction::triggered, this, &MainWindow::restore_backup);

  actions_ = {refresh, getvar, wait, flash, erase, backup, verify, restore};

  auto* file_menu = menuBar()->addMenu(QStringLiteral("&File"));
  QAction* exit = file_menu->addAction(QStringLiteral("E&xit"));
  connect(exit, &QAction::triggered, this, &QWidget::close);

  auto* device_menu = menuBar()->addMenu(QStringLiteral("&Devices"));
  device_menu->addAction(refresh);
  device_menu->addAction(getvar);
  device_menu->addAction(wait);

  auto* operations_menu = menuBar()->addMenu(QStringLiteral("&Operations"));
  operations_menu->addAction(flash);
  operations_menu->addAction(erase);
  operations_menu->addSeparator();
  operations_menu->addAction(backup);
  operations_menu->addAction(verify);
  operations_menu->addAction(restore);

  auto* help_menu = menuBar()->addMenu(QStringLiteral("&Help"));
  QAction* about = help_menu->addAction(QStringLiteral("&About ft"));
  connect(about, &QAction::triggered, this, [this] {
    QMessageBox::about(
        this, QStringLiteral("About ft"),
        QStringLiteral("<b>ft</b> %1<br><br>Qt %2 (LGPLv3), dynamically linked. "
                       "See third_party/qt/ for the license text and notices.")
            .arg(QString::fromUtf8(FT_VERSION), QString::fromLatin1(qVersion())));
  });

  auto* toolbar = addToolBar(QStringLiteral("Main"));
  toolbar->setMovable(false);
  toolbar->addAction(refresh);
  toolbar->addAction(getvar);
  toolbar->addAction(wait);
  toolbar->addSeparator();
  toolbar->addAction(flash);
  toolbar->addAction(erase);
  toolbar->addAction(backup);
  toolbar->addAction(verify);
  toolbar->addAction(restore);

  connect(table_, &QTableWidget::itemSelectionChanged, this, &MainWindow::update_target_label);
  connect(this, &MainWindow::operation_finished, this, &MainWindow::advance_smoke);
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (busy_) {
    QMessageBox::information(
        this, QStringLiteral("ft"),
        QStringLiteral("An operation is still running. Wait for it to finish before closing."));
    event->ignore();
    return;
  }
  QMainWindow::closeEvent(event);
}

void MainWindow::append_log(const QString& text) {
  if (text.isEmpty()) {
    return;
  }
  log_->appendPlainText(text);
  if (echo_log_) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);
  }
}

void MainWindow::append_error(const core::Error& error) {
  append_log(QStringLiteral("Error [%1, exit %2]: %3")
                 .arg(utf8(core::error_code_name(error.code)))
                 .arg(core::exit_code_value(error.code))
                 .arg(utf8(error.message)));
  if (!error.hint.empty()) {
    append_log(QStringLiteral("Hint: %1").arg(utf8(error.hint)));
  }
  if (error.exit_status.has_value()) {
    append_log(QStringLiteral("Tool exit status: %1").arg(*error.exit_status));
  }
  for (const std::string& item : error.context) {
    append_log(utf8(item));
  }
}

void MainWindow::set_busy(bool busy, const QString& message) {
  busy_ = busy;
  for (QAction* action : actions_) {
    action->setEnabled(!busy);
  }
  if (QWidget* central = centralWidget()) {
    central->setEnabled(!busy);
  }
  statusBar()->showMessage(busy ? (message.isEmpty() ? QStringLiteral("Working...") : message)
                                : QStringLiteral("Ready"));
}

void MainWindow::populate_devices(const services::DeviceList& list) {
  const std::optional<std::string> previous = selected_serial();
  table_->clearSelection();
  table_->clearContents();
  table_->setRowCount(static_cast<int>(list.devices.size()));

  for (int row = 0; row < table_->rowCount(); ++row) {
    const domain::DeviceGroup& group = list.devices[static_cast<std::size_t>(row)];
    QStringList transports;
    QStringList details;
    details << event_states(group);
    for (const domain::Device& observation : group.observations) {
      transports << utf8(domain::to_string(observation.transport));
      for (const auto& [key, value] : observation.properties) {
        const QString property = QStringLiteral("%1: %2").arg(utf8(key), utf8(value));
        if (!details.contains(property)) {
          details << property;
        }
      }
    }

    table_->setItem(row, 0, new QTableWidgetItem(utf8(group.serial)));
    table_->setItem(row, 1, new QTableWidgetItem(utf8(domain::to_string(group.state))));
    table_->setItem(row, 2, new QTableWidgetItem(transports.join(QStringLiteral(", "))));
    table_->setItem(row, 3, new QTableWidgetItem(details.join(QStringLiteral("; "))));
  }
  table_->resizeColumnsToContents();

  bool restored = false;
  if (previous.has_value()) {
    for (int row = 0; row < table_->rowCount(); ++row) {
      if (list.devices[static_cast<std::size_t>(row)].serial == *previous) {
        table_->selectRow(row);
        restored = true;
        break;
      }
    }
  }
  if (!restored && table_->rowCount() == 1) {
    table_->selectRow(0);
  }
  update_target_label();

  append_log(QStringLiteral("Devices: %1").arg(table_->rowCount()));
  if (list.devices.empty()) {
    append_log(QStringLiteral("No devices detected."));
  }
  for (const std::string& warning : list.warnings) {
    append_log(QStringLiteral("Warning: %1").arg(utf8(warning)));
  }
}

void MainWindow::refresh_devices() {
  const domain::ToolPaths tools = tools_;
  run_async<core::Result<services::DeviceList>>(
      QStringLiteral("Refreshing devices..."),
      [tools] {
        services::DeviceService service;
        return service.list(tools, observation_process());
      },
      [this](core::Result<services::DeviceList> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        populate_devices(result.value());
      });
}

std::optional<std::string> MainWindow::selected_serial() const {
  if (table_->selectionModel() == nullptr) {
    return std::nullopt;
  }
  const QModelIndexList rows = table_->selectionModel()->selectedRows();
  if (rows.isEmpty()) {
    return std::nullopt;
  }
  const int row = rows.first().row();
  const QTableWidgetItem* item = table_->item(row, 0);
  if (item == nullptr) {
    return std::nullopt;
  }
  return utf8_bytes(item->text());
}

void MainWindow::update_target_label() {
  const std::optional<std::string> serial = selected_serial();
  target_label_->setText(serial.has_value()
                             ? QStringLiteral("Target: %1").arg(utf8(*serial))
                             : QStringLiteral("Target: auto (single fastboot device)"));
}

void MainWindow::run_getvar() {
  const QString variable = getvar_edit_->text().trimmed();
  if (variable.isEmpty()) {
    append_log(QStringLiteral("Getvar variable must not be empty."));
    return;
  }
  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const std::string variable_utf8 = utf8_bytes(variable);

  run_async<core::Result<services::GetvarResult>>(
      QStringLiteral("Reading fastboot variable..."),
      [tools, serial, variable_utf8] {
        services::DeviceService service;
        return service.getvar(serial, variable_utf8, tools, observation_process());
      },
      [this](core::Result<services::GetvarResult> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::GetvarResult& value = result.value();
        append_log(QStringLiteral("getvar %1 on %2:")
                       .arg(utf8(value.variable), utf8(value.serial)));
        if (value.entries.empty()) {
          append_log(QStringLiteral("  (no entries)"));
        }
        for (const domain::GetvarEntry& entry : value.entries) {
          append_log(QStringLiteral("  %1: %2").arg(utf8(entry.key), utf8(entry.value)));
        }
        for (const std::string& warning : value.warnings) {
          append_log(QStringLiteral("Warning: %1").arg(utf8(warning)));
        }
      });
}

void MainWindow::run_wait() {
  const domain::DeviceState target =
      domain::device_state_from_token(utf8_bytes(wait_state_combo_->currentText()));
  if (target == domain::DeviceState::Unknown) {
    append_log(QStringLiteral("Invalid wait target."));
    return;
  }
  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const int timeout_seconds = wait_timeout_spin_->value();

  run_async<core::Result<services::WaitResult>>(
      QStringLiteral("Waiting for device state..."),
      [tools, serial, target, timeout_seconds] {
        services::DeviceService service;
        auto selected = service.select(serial, tools, observation_process());
        if (!selected.ok()) {
          return core::Result<services::WaitResult>{selected.error()};
        }
        services::WaitOptions options;
        options.tools = tools;
        options.process = observation_process();
        options.timeout = timeout_seconds == 0
                              ? std::chrono::milliseconds::zero()
                              : std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::seconds(timeout_seconds));
        options.poll_interval = std::chrono::milliseconds(500);
        return service.wait_for(selected.value().serial, target, options);
      },
      [this](core::Result<services::WaitResult> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::WaitResult& value = result.value();
        if (value.reached) {
          append_log(QStringLiteral("Device '%1' reached '%2' after %3 poll(s).")
                         .arg(utf8(value.serial), utf8(domain::to_string(value.target)),
                              QString::number(value.polls)));
        } else {
          QString text = QStringLiteral("Timed out waiting for '%1' to reach '%2' after %3 poll(s).")
                             .arg(utf8(value.serial), utf8(domain::to_string(value.target)),
                                  QString::number(value.polls));
          if (value.target_device.has_value()) {
            text += QStringLiteral(" Last observation: %1.").arg(event_states(*value.target_device));
          }
          append_log(text);
        }
        for (const std::string& warning : value.warnings) {
          append_log(QStringLiteral("Warning: %1").arg(utf8(warning)));
        }
      });
}

void MainWindow::flash_image() {
  bool ok = false;
  const QString partition = QInputDialog::getText(
      this, QStringLiteral("Flash image"), QStringLiteral("Target partition:"),
      QLineEdit::Normal, QString(), &ok);
  if (!ok || partition.trimmed().isEmpty()) {
    return;
  }
  const QString image_path =
      QFileDialog::getOpenFileName(this, QStringLiteral("Select image"), QString(),
                                   QStringLiteral("Images (*.img *.bin);;All files (*)"));
  if (image_path.isEmpty()) {
    return;
  }

  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const std::string partition_utf8 = utf8_bytes(partition.trimmed());
  const std::filesystem::path image = path_from_text(image_path);

  run_async<core::Result<services::PreparedOperation>>(
      QStringLiteral("Preparing flash..."),
      [tools, serial, partition_utf8, image] {
        services::FlashService service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = partition_utf8;
        request.image = image;
        return service.prepare_flash(request, tools, observation_process());
      },
      [this, tools, partition_utf8, image](core::Result<services::PreparedOperation> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::PreparedOperation prepared = result.value();
        if (!prepared.image_fingerprint.has_value()) {
          append_log(QStringLiteral("Internal error: flash preparation returned no fingerprint."));
          return;
        }
        const core::FileFingerprint& fingerprint = *prepared.image_fingerprint;
        const QString summary =
            QStringLiteral("Target serial: %1\nPartition: %2\nImage: %3\nSize: %4 bytes\n"
                           "SHA-256: %5")
                .arg(utf8(prepared.device.serial), utf8(partition_utf8), path_text(image),
                     QString::number(fingerprint.size), utf8(fingerprint.sha256));
        ConfirmDialog dialog(QStringLiteral("Confirm flash"), summary,
                             utf8(prepared.command.risk_note), QStringLiteral("Flash"), this);
        if (dialog.exec() != QDialog::Accepted) {
          append_log(QStringLiteral("Flash cancelled."));
          return;
        }

        const std::string token = services::flash_confirmation_token(
            prepared.device.serial, partition_utf8, fingerprint);
        run_async<core::Result<void>>(
            QStringLiteral("Flashing..."),
            [tools, prepared, partition_utf8, image, token] {
              services::FlashService service;
              services::FlashRequest request;
              request.serial = prepared.device.serial;
              request.partition = partition_utf8;
              request.image = image;
              request.confirmed = true;
              request.confirmation_token = token;
              return service.flash(request, tools, operation_processes());
            },
            [this, prepared, partition_utf8, image](core::Result<void> result) {
              if (!result.ok()) {
                append_error(result.error());
                return;
              }
              append_log(QStringLiteral("Flash completed: partition '%1' on device '%2' "
                                        "(image %3).")
                             .arg(utf8(partition_utf8), utf8(prepared.device.serial),
                                  path_text(image)));
            });
      });
}

void MainWindow::erase_partition() {
  bool ok = false;
  const QString partition = QInputDialog::getText(
      this, QStringLiteral("Erase partition"), QStringLiteral("Target partition:"),
      QLineEdit::Normal, QString(), &ok);
  if (!ok || partition.trimmed().isEmpty()) {
    return;
  }

  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const std::string partition_utf8 = utf8_bytes(partition.trimmed());

  run_async<core::Result<services::PreparedOperation>>(
      QStringLiteral("Preparing erase..."),
      [tools, serial, partition_utf8] {
        services::FlashService service;
        services::EraseRequest request;
        request.serial = serial;
        request.partition = partition_utf8;
        return service.prepare_erase(request, tools, observation_process());
      },
      [this, tools, partition_utf8](core::Result<services::PreparedOperation> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::PreparedOperation prepared = result.value();
        const QString summary = QStringLiteral("Target serial: %1\nPartition: %2")
                                    .arg(utf8(prepared.device.serial), utf8(partition_utf8));
        ConfirmDialog dialog(QStringLiteral("Confirm erase"), summary,
                             utf8(prepared.command.risk_note), QStringLiteral("Erase"), this);
        if (dialog.exec() != QDialog::Accepted) {
          append_log(QStringLiteral("Erase cancelled."));
          return;
        }

        const std::string token =
            services::erase_confirmation_token(prepared.device.serial, partition_utf8);
        run_async<core::Result<void>>(
            QStringLiteral("Erasing..."),
            [tools, prepared, partition_utf8, token] {
              services::FlashService service;
              services::EraseRequest request;
              request.serial = prepared.device.serial;
              request.partition = partition_utf8;
              request.confirmed = true;
              request.confirmation_token = token;
              return service.erase(request, tools, operation_processes());
            },
            [this, prepared, partition_utf8](core::Result<void> result) {
              if (!result.ok()) {
                append_error(result.error());
                return;
              }
              append_log(QStringLiteral("Erase completed: partition '%1' on device '%2'.")
                             .arg(utf8(partition_utf8), utf8(prepared.device.serial)));
            });
      });
}

void MainWindow::backup_partition() {
  bool ok = false;
  const QString partition = QInputDialog::getText(
      this, QStringLiteral("Backup partition"), QStringLiteral("Source partition:"),
      QLineEdit::Normal, QString(), &ok);
  if (!ok || partition.trimmed().isEmpty()) {
    return;
  }
  const QString output = QFileDialog::getSaveFileName(
      this, QStringLiteral("Save backup image"), QString(),
      QStringLiteral("Images (*.img);;All files (*)"));
  if (output.isEmpty()) {
    return;
  }

  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const std::string partition_utf8 = utf8_bytes(partition.trimmed());
  const std::filesystem::path image = path_from_text(output);

  run_async<core::Result<services::BackupResult>>(
      QStringLiteral("Backing up partition..."),
      [tools, serial, partition_utf8, image] {
        services::BackupService service;
        services::BackupRequest request;
        request.serial = serial;
        request.partition = partition_utf8;
        request.image = image;
        return service.backup(request, tools, operation_processes());
      },
      [this](core::Result<services::BackupResult> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::BackupResult& value = result.value();
        append_log(QStringLiteral("Backup completed: partition '%1' from device '%2'.")
                       .arg(utf8(value.partition), utf8(value.serial)));
        append_log(QStringLiteral("Image: %1 (%2 bytes)").arg(path_text(value.image),
                                                              QString::number(value.fingerprint.size)));
        append_log(QStringLiteral("Manifest: %1").arg(path_text(value.manifest)));
        append_log(QStringLiteral("SHA-256: %1").arg(utf8(value.fingerprint.sha256)));
      });
}

void MainWindow::verify_backup() {
  const QString image_path =
      QFileDialog::getOpenFileName(this, QStringLiteral("Select backup image"), QString(),
                                   QStringLiteral("Images (*.img *.bin);;All files (*)"));
  if (image_path.isEmpty()) {
    return;
  }
  const std::filesystem::path image = path_from_text(image_path);

  run_async<core::Result<services::VerifyResult>>(
      QStringLiteral("Verifying backup..."),
      [image] {
        services::BackupService service;
        return service.verify(image);
      },
      [this](core::Result<services::VerifyResult> result) {
        if (!result.ok()) {
          append_error(result.error());
          return;
        }
        const services::VerifyResult& value = result.value();
        append_log(QStringLiteral("Backup is valid: %1").arg(path_text(value.image)));
        append_log(QStringLiteral("Partition: %1, source serial: %2, size: %3 bytes")
                       .arg(utf8(value.partition), utf8(value.serial),
                            QString::number(value.fingerprint.size)));
        append_log(QStringLiteral("SHA-256: %1").arg(utf8(value.fingerprint.sha256)));
        append_log(QStringLiteral("Manifest: %1").arg(path_text(value.manifest)));
      });
}

void MainWindow::restore_backup() {
  const QString image_path =
      QFileDialog::getOpenFileName(this, QStringLiteral("Select backup image"), QString(),
                                   QStringLiteral("Images (*.img *.bin);;All files (*)"));
  if (image_path.isEmpty()) {
    return;
  }

  const std::optional<std::string> serial = selected_serial();
  const domain::ToolPaths tools = tools_;
  const std::filesystem::path image = path_from_text(image_path);

  run_async<RestorePreparation>(
      QStringLiteral("Verifying and preparing restore..."),
      [tools, serial, image] {
        RestorePreparation preparation;
        services::BackupService backup_service;
        auto verified = backup_service.verify(image);
        if (!verified.ok()) {
          preparation.error = verified.error();
          return preparation;
        }
        services::FlashService flash_service;
        services::FlashRequest request;
        request.serial = serial;
        request.partition = verified.value().partition;
        request.image = image;
        auto prepared = flash_service.prepare_flash(request, tools, observation_process());
        if (!prepared.ok()) {
          preparation.error = prepared.error();
          return preparation;
        }
        if (!prepared.value().image_fingerprint.has_value() ||
            prepared.value().image_fingerprint->sha256 != verified.value().fingerprint.sha256) {
          preparation.error = core::Error{
              core::ErrorCode::IoError, "backup image changed after verification",
              "rerun restore; the image no longer matches its manifest", {}};
          return preparation;
        }
        preparation.ok = true;
        preparation.verified = verified.value();
        preparation.prepared = prepared.value();
        return preparation;
      },
      [this, tools, image](RestorePreparation preparation) {
        if (!preparation.ok) {
          append_error(preparation.error);
          return;
        }
        const services::VerifyResult& verified = preparation.verified;
        const services::PreparedOperation& prepared = preparation.prepared;
        if (!prepared.image_fingerprint.has_value()) {
          append_log(QStringLiteral("Internal error: restore preparation returned no fingerprint."));
          return;
        }
        const core::FileFingerprint& fingerprint = *prepared.image_fingerprint;
        const QString summary =
            QStringLiteral("Target serial: %1\nPartition: %2\nImage: %3\nSize: %4 bytes\n"
                           "SHA-256: %5\nManifest: %6\nBackup source serial: %7")
                .arg(utf8(prepared.device.serial), utf8(verified.partition), path_text(image),
                     QString::number(fingerprint.size), utf8(fingerprint.sha256),
                     path_text(verified.manifest), utf8(verified.serial));
        ConfirmDialog dialog(QStringLiteral("Confirm restore"), summary,
                             utf8(prepared.command.risk_note), QStringLiteral("Restore"), this);
        if (dialog.exec() != QDialog::Accepted) {
          append_log(QStringLiteral("Restore cancelled."));
          return;
        }

        const std::string token = services::flash_confirmation_token(
            prepared.device.serial, verified.partition, fingerprint);
        run_async<core::Result<void>>(
            QStringLiteral("Restoring backup..."),
            [tools, prepared, verified, image, token] {
              services::FlashService service;
              services::FlashRequest request;
              request.serial = prepared.device.serial;
              request.partition = verified.partition;
              request.image = image;
              request.confirmed = true;
              request.confirmation_token = token;
              return service.flash(request, tools, operation_processes());
            },
            [this, prepared, verified, image](core::Result<void> result) {
              if (!result.ok()) {
                append_error(result.error());
                return;
              }
              append_log(QStringLiteral("Restore completed: partition '%1' on device '%2' "
                                        "(image %3).")
                             .arg(utf8(verified.partition), utf8(prepared.device.serial),
                                  path_text(image)));
            });
      });
}

}  // namespace ft::gui
