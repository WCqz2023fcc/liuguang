#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>

#include <cstdio>
#include <optional>
#include <string>

#include "gui/app_backend.h"
#include "gui/device_list_model.h"
#include "gui/notification_center.h"
#include "gui/toast_center.h"
#include "gui/window_chrome.h"
#include "services/tool_locator.h"

namespace {

struct WindowSize {
  int width = 0;
  int height = 0;
};

std::optional<WindowSize> parse_size(const QString& value) {
  const QStringList parts =
      value.split(QRegularExpression(QStringLiteral("[xX]")), Qt::SkipEmptyParts);
  if (parts.size() != 2) {
    return std::nullopt;
  }
  bool width_ok = false;
  bool height_ok = false;
  const int width = parts.at(0).toInt(&width_ok);
  const int height = parts.at(1).toInt(&height_ok);
  if (!width_ok || !height_ok || width <= 0 || height <= 0) {
    return std::nullopt;
  }
  return WindowSize{width, height};
}

}  // namespace

int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("liuguang"));
  QCoreApplication::setApplicationVersion(QString::fromUtf8(FT_VERSION));
  QCoreApplication::setOrganizationName(QStringLiteral("liuguang"));
  QGuiApplication::setApplicationDisplayName(QStringLiteral("流光 Liuguang"));
  QGuiApplication::setDesktopFileName(QStringLiteral("liuguang"));

  QIcon window_icon;
  for (const char* size : {"16", "32", "48", "128", "256", "512"}) {
    window_icon.addFile(QStringLiteral(":/assets/icons/liuguang-%1.png").arg(QLatin1String(size)));
  }
  QGuiApplication::setWindowIcon(window_icon);

  QCommandLineParser parser;
  parser.setApplicationDescription(
      QStringLiteral("流光 Liuguang — Qt Quick / QML front-end for the Android flashing core"));
  parser.addHelpOption();
  parser.addVersionOption();

  QCommandLineOption smoke_option(
      QStringLiteral("smoke"),
      QStringLiteral("Run refresh, getvar and wait once against the configured tools, print the "
                     "log to stderr, and exit (for automated smoke tests)."));
  QCommandLineOption demo_option(
      QStringLiteral("demo"),
      QStringLiteral("Show the built-in QML shell data instead of calling ft_core services."));
  QCommandLineOption adb_option(QStringLiteral("adb-path"),
                                QStringLiteral("Override the adb executable path."),
                                QStringLiteral("path"));
  QCommandLineOption fastboot_option(QStringLiteral("fastboot-path"),
                                     QStringLiteral("Override the fastboot executable path."),
                                     QStringLiteral("path"));
  QCommandLineOption screenshot_option(
      QStringLiteral("screenshot"),
      QStringLiteral("Load once, save a PNG of the window, and exit (development aid)."),
      QStringLiteral("path"));
  QCommandLineOption size_option(QStringLiteral("size"),
                                 QStringLiteral("Initial window size for screenshots, e.g. 1280x800."),
                                 QStringLiteral("WxH"));
  parser.addOption(smoke_option);
  parser.addOption(demo_option);
  parser.addOption(adb_option);
  parser.addOption(fastboot_option);
  parser.addOption(screenshot_option);
  parser.addOption(size_option);
  parser.process(app);

  const bool smoke = parser.isSet(smoke_option);
  const bool demo = parser.isSet(demo_option);
  const QString screenshot_path = parser.value(screenshot_option);
  const bool headless = smoke || !screenshot_path.isEmpty();
  if (smoke && demo) {
    std::fprintf(stderr, "liuguang: --smoke and --demo cannot be combined\n");
    return 2;
  }
  if (smoke && !screenshot_path.isEmpty()) {
    std::fprintf(stderr, "liuguang: --smoke and --screenshot cannot be combined\n");
    return 2;
  }

  WindowSize window_size;
  if (parser.isSet(size_option)) {
    const auto parsed = parse_size(parser.value(size_option));
    if (!parsed.has_value()) {
      std::fprintf(stderr, "liuguang: --size expects WxH, for example 1280x800\n");
      return 2;
    }
    window_size = *parsed;
  }

  std::optional<std::string> adb_override;
  if (parser.isSet(adb_option)) {
    adb_override = parser.value(adb_option).toUtf8().toStdString();
  }
  std::optional<std::string> fastboot_override;
  if (parser.isSet(fastboot_option)) {
    fastboot_override = parser.value(fastboot_option).toUtf8().toStdString();
  }

  const auto locator = ft::services::ToolLocator::for_host();
  const std::string adb = locator.resolve("adb", adb_override);
  const std::string fastboot = locator.resolve("fastboot", fastboot_override);

  qmlRegisterType<ft::gui::AppBackend>("Ft.Gui", 1, 0, "AppBackend");
  qmlRegisterType<ft::gui::AiController>("Ft.Gui", 1, 0, "AiController");
  qmlRegisterType<ft::gui::DeviceListModel>("Ft.Gui", 1, 0, "DeviceListModel");
  qmlRegisterType<ft::gui::NotificationCenter>("Ft.Gui", 1, 0, "NotificationCenter");
  qmlRegisterType<ft::gui::ToastCenter>("Ft.Gui", 1, 0, "ToastCenter");
  qmlRegisterType<ft::gui::WindowChrome>("Ft.Gui", 1, 0, "WindowChrome");

  QQmlApplicationEngine engine;
  engine.addImportPath(QStringLiteral("qrc:/qml"));
  engine.setInitialProperties({
      {QStringLiteral("startupAdb"), QString::fromUtf8(adb.data(), static_cast<qsizetype>(adb.size()))},
      {QStringLiteral("startupFastboot"),
       QString::fromUtf8(fastboot.data(), static_cast<qsizetype>(fastboot.size()))},
      {QStringLiteral("startupDemo"), demo},
      {QStringLiteral("startupSmoke"), smoke},
      {QStringLiteral("startupHeadless"), headless},
      {QStringLiteral("startupWidth"), window_size.width},
      {QStringLiteral("startupHeight"), window_size.height},
  });
  engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
  if (engine.rootObjects().isEmpty()) {
    return 1;
  }

  auto* root = engine.rootObjects().constFirst();
  auto* window = qobject_cast<QQuickWindow*>(root);
  if (window == nullptr) {
    std::fprintf(stderr, "liuguang: root QML object is not a Window\n");
    return 1;
  }

  int exit_code = 0;
  bool timed_out = false;
  if (headless) {
    auto* poll = new QTimer(&app);
    poll->setInterval(50);
    QObject::connect(poll, &QTimer::timeout, &app, [&] {
      if (smoke && root->property("smokeDone").toBool()) {
        poll->stop();
        app.quit();
        return;
      }
      if (!screenshot_path.isEmpty() && root->property("initialLoadFinished").toBool()) {
        poll->stop();
        QTimer::singleShot(300, &app, [&] {
          const QImage image = window->grabWindow();
          if (image.isNull() || !image.save(screenshot_path)) {
            std::fprintf(stderr, "liuguang: could not save screenshot to %s\n",
                         screenshot_path.toUtf8().constData());
            exit_code = 1;
          }
          app.quit();
        });
      }
    });
    poll->start();
    QTimer::singleShot(20000, &app, [&] {
      timed_out = true;
      std::fprintf(stderr, "liuguang: headless run timed out\n");
      exit_code = 1;
      app.quit();
    });
  }

  const int result = app.exec();
  if (timed_out) {
    return exit_code;
  }
  return result == 0 ? exit_code : result;
}
