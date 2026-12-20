#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdio>
#include <optional>
#include <string>
#include <utility>

#include "domain/command.h"
#include "gui/main_window.h"
#include "services/tool_locator.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("ft-gui"));
  QCoreApplication::setApplicationVersion(QString::fromUtf8(FT_VERSION));
  QCoreApplication::setOrganizationName(QStringLiteral("ft"));

  QCommandLineParser parser;
  parser.setApplicationDescription(
      QStringLiteral("ft — Qt 6 Widgets front-end for the Android flashing core"));
  parser.addHelpOption();
  parser.addVersionOption();

  QCommandLineOption smoke_option(
      QStringLiteral("smoke"),
      QStringLiteral("Refresh devices once, print the log, and exit (for automated smoke tests)."));
  QCommandLineOption adb_option(QStringLiteral("adb-path"),
                                QStringLiteral("Override the adb executable path."),
                                QStringLiteral("path"));
  QCommandLineOption fastboot_option(QStringLiteral("fastboot-path"),
                                     QStringLiteral("Override the fastboot executable path."),
                                     QStringLiteral("path"));
  QCommandLineOption screenshot_option(
      QStringLiteral("screenshot"),
      QStringLiteral("Refresh once, save a PNG of the window, and exit (development aid)."),
      QStringLiteral("path"));
  parser.addOption(smoke_option);
  parser.addOption(adb_option);
  parser.addOption(fastboot_option);
  parser.addOption(screenshot_option);
  parser.process(app);

  std::optional<std::string> adb_override;
  if (parser.isSet(adb_option)) {
    adb_override = parser.value(adb_option).toUtf8().toStdString();
  }
  std::optional<std::string> fastboot_override;
  if (parser.isSet(fastboot_option)) {
    fastboot_override = parser.value(fastboot_option).toUtf8().toStdString();
  }

  const auto locator = ft::services::ToolLocator::for_host();
  ft::domain::ToolPaths tools;
  tools.adb = locator.resolve("adb", adb_override);
  tools.fastboot = locator.resolve("fastboot", fastboot_override);

  ft::gui::MainWindow window(std::move(tools));
  const bool smoke = parser.isSet(smoke_option);
  const QString screenshot_path = parser.value(screenshot_option);
  const bool headless = smoke || !screenshot_path.isEmpty();
  if (smoke) {
    window.set_echo_log(true);
    window.set_smoke(true);
    QObject::connect(&window, &ft::gui::MainWindow::smoke_finished, &app,
                     &QCoreApplication::quit);
    QTimer::singleShot(20000, &app, &QCoreApplication::quit);
  } else if (headless) {
    QObject::connect(&window, &ft::gui::MainWindow::operation_finished, &app,
                     [&app, &window, screenshot_path] {
                       if (!screenshot_path.isEmpty() &&
                           !window.grab().save(screenshot_path)) {
                         std::fprintf(stderr, "ft-gui: could not save screenshot to %s\n",
                                      screenshot_path.toUtf8().constData());
                       }
                       app.quit();
                     });
    QTimer::singleShot(20000, &app, &QCoreApplication::quit);
  }
  window.show();
  window.start();
  return app.exec();
}
