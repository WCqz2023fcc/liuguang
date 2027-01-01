#include <QCoreApplication>
#include <QEventLoop>
#include <QString>
#include <QTimer>

#include <gtest/gtest.h>

#include "gui/device_list_model.h"
#include "gui/notification_center.h"
#include "gui/toast_center.h"

using ft::gui::DeviceListModel;
using ft::gui::DeviceRecord;
using ft::gui::NotificationCenter;
using ft::gui::ToastCenter;
using ft::gui::device_codename_display;

namespace {

void spin(int milliseconds) {
  QEventLoop loop;
  QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
  loop.exec();
}

}  // namespace

TEST(NotificationCenter, StartsRunningAndUpdatesInPlace) {
  NotificationCenter center(nullptr, 20, 20);
  int state_changes = 0;
  QObject::connect(&center, &NotificationCenter::stateChanged, [&state_changes] {
    ++state_changes;
  });

  center.start("job", QStringLiteral("正在刷入"), QStringLiteral("第 1 步"), 0.25);
  EXPECT_EQ(center.state(), QStringLiteral("running"));
  EXPECT_TRUE(center.visible());
  EXPECT_TRUE(center.hasActiveTask());
  EXPECT_EQ(center.id(), QStringLiteral("job"));
  EXPECT_EQ(center.title(), QStringLiteral("正在刷入"));
  EXPECT_EQ(center.detail(), QStringLiteral("第 1 步"));
  EXPECT_DOUBLE_EQ(center.progress(), 0.25);
  EXPECT_EQ(state_changes, 1);

  center.update("job", QStringLiteral("正在刷入"), QStringLiteral("第 2 步"), 0.5);
  center.start("job", QStringLiteral("正在刷入"), QStringLiteral("第 3 步"), 0.75);
  EXPECT_EQ(center.state(), QStringLiteral("running"));
  EXPECT_EQ(center.detail(), QStringLiteral("第 3 步"));
  EXPECT_DOUBLE_EQ(center.progress(), 0.75);
  EXPECT_EQ(state_changes, 1);

  center.dismiss();
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  EXPECT_FALSE(center.visible());
}

TEST(NotificationCenter, SuccessAutoHidesAndInfoAutoHides) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("job", QStringLiteral("正在重启"));
  center.succeed("job", QStringLiteral("重启完成"), QStringLiteral("已重启到系统"));
  EXPECT_EQ(center.state(), QStringLiteral("success"));
  EXPECT_TRUE(center.visible());
  spin(60);
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  EXPECT_FALSE(center.visible());

  center.inform(QString(), QStringLiteral("提示"), QStringLiteral("普通信息"));
  EXPECT_EQ(center.state(), QStringLiteral("info"));
  EXPECT_TRUE(center.visible());
  spin(60);
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
}

TEST(NotificationCenter, FailureStaysUntilDismissed) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("job", QStringLiteral("正在刷入"));
  center.fail("job", QStringLiteral("刷写失败"), QStringLiteral("设备不在 Fastboot"));
  EXPECT_EQ(center.state(), QStringLiteral("error"));
  EXPECT_TRUE(center.visible());
  spin(60);
  EXPECT_EQ(center.state(), QStringLiteral("error"));
  center.dismiss();
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
}

TEST(NotificationCenter, StaleResultsDoNotReplaceANewerTask) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("first", QStringLiteral("任务一"));
  center.start("second", QStringLiteral("任务二"));
  EXPECT_EQ(center.id(), QStringLiteral("second"));
  center.succeed("first", QStringLiteral("旧结果"));
  EXPECT_EQ(center.state(), QStringLiteral("running"));
  EXPECT_EQ(center.id(), QStringLiteral("second"));
  center.succeed("second", QStringLiteral("新结果"));
  EXPECT_EQ(center.state(), QStringLiteral("success"));
  EXPECT_EQ(center.title(), QStringLiteral("新结果"));
}

TEST(NotificationCenter, ExpandedSuccessPausesAutoHide) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("job", QStringLiteral("任务"));
  center.succeed("job", QStringLiteral("成功"));
  center.expand();
  EXPECT_TRUE(center.expanded());
  spin(60);
  EXPECT_EQ(center.state(), QStringLiteral("success"));
  center.collapse();
  spin(60);
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
}

TEST(NotificationCenter, DismissedRunningTaskStillDeliversItsResult) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("job", QStringLiteral("任务"));
  center.dismiss();
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  center.succeed(QString(), QStringLiteral("完成"), QStringLiteral("结果仍可见"));
  EXPECT_EQ(center.state(), QStringLiteral("success"));
  EXPECT_TRUE(center.visible());
}

TEST(NotificationCenter, HideIfRunningOnlyHidesTheMatchingTask) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("one", QStringLiteral("预检"));
  center.hideIfRunning("other");
  EXPECT_EQ(center.state(), QStringLiteral("running"));
  center.hideIfRunning("one");
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  EXPECT_FALSE(center.hasActiveTask());
}

TEST(NotificationCenter, DismissedPreflightStillClearsTheActiveTask) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("job", QStringLiteral("预检"));
  center.dismiss();
  EXPECT_TRUE(center.hasActiveTask());
  center.hideIfRunning("job");
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  EXPECT_FALSE(center.hasActiveTask());
}

TEST(NotificationCenter, ProgressDoesNotResurrectADismissedTask) {
  NotificationCenter center(nullptr, 20, 20);
  center.start("recipe", QStringLiteral("配方回放"), QStringLiteral("第 1 步"), 0.0);
  center.dismiss();
  center.start("recipe", QStringLiteral("配方回放"), QStringLiteral("第 2 步"), 0.5);
  EXPECT_EQ(center.state(), QStringLiteral("hidden"));
  EXPECT_FALSE(center.visible());
  center.succeed(QString(), QStringLiteral("配方回放完成"));
  EXPECT_EQ(center.state(), QStringLiteral("success"));
  EXPECT_TRUE(center.visible());
}

TEST(NotificationCenter, CancellableRunningTaskRequestsCancelOnce) {
  NotificationCenter center(nullptr, 20, 20);
  int requests = 0;
  QObject::connect(&center, &NotificationCenter::cancelRequested, [&requests] {
    ++requests;
  });

  center.start("wait", QStringLiteral("等待设备进入 Fastboot…"));
  EXPECT_FALSE(center.cancellable());
  center.requestCancel();
  EXPECT_EQ(requests, 0);

  center.setCancellable("other", true);
  EXPECT_FALSE(center.cancellable());
  center.setCancellable("wait", true);
  EXPECT_TRUE(center.cancellable());
  center.requestCancel();
  EXPECT_EQ(requests, 1);
  EXPECT_FALSE(center.cancellable());
  center.requestCancel();
  EXPECT_EQ(requests, 1);

  center.start("next", QStringLiteral("下一步"));
  center.setCancellable("next", true);
  EXPECT_TRUE(center.cancellable());
  center.succeed("next", QStringLiteral("完成"));
  EXPECT_FALSE(center.cancellable());
}

TEST(ToastCenter, WarningIsOrangeNonBlockingAndAutoHides) {
  ToastCenter toasts(nullptr, 20, 0, 20, 4);
  int changes = 0;
  QObject::connect(&toasts, &ToastCenter::changed, [&changes] { ++changes; });

  toasts.warn(QStringLiteral("配方文件 SHA-256 不一致"),
              QStringLiteral("文件内容与配方记录不同，继续回放将使用当前文件"));
  ASSERT_EQ(toasts.count(), 1);
  EXPECT_TRUE(toasts.visible());
  ASSERT_EQ(toasts.toasts().size(), 1);
  const QVariantMap warning = toasts.toasts().first().toMap();
  EXPECT_EQ(warning.value(QStringLiteral("tone")).toString(),
            QStringLiteral("warning"));
  EXPECT_EQ(warning.value(QStringLiteral("title")).toString(),
            QStringLiteral("配方文件 SHA-256 不一致"));
  EXPECT_FALSE(warning.value(QStringLiteral("message")).toString().isEmpty());
  EXPECT_EQ(changes, 1);

  // Warnings dismiss themselves and never block the page while visible.
  spin(60);
  EXPECT_EQ(toasts.count(), 0);
  EXPECT_FALSE(toasts.visible());
  EXPECT_EQ(changes, 2);
}

TEST(ToastCenter, ErrorStaysUntilDismissedAndCapEvictsOldest) {
  ToastCenter toasts(nullptr, 0, 0, 0, 3);
  toasts.error(QStringLiteral("配方文件不可用"), QStringLiteral("文件不存在"));
  spin(40);
  ASSERT_EQ(toasts.count(), 1);
  EXPECT_EQ(toasts.toasts().first().toMap().value(QStringLiteral("tone")).toString(),
            QStringLiteral("error"));

  toasts.warn(QStringLiteral("警告一"));
  toasts.warn(QStringLiteral("警告二"));
  toasts.warn(QStringLiteral("警告三"));
  ASSERT_EQ(toasts.count(), 3);
  // The oldest entry (the error) was evicted by the display cap.
  const QVariantMap first = toasts.toasts().first().toMap();
  EXPECT_EQ(first.value(QStringLiteral("title")).toString(), QStringLiteral("警告一"));
  EXPECT_EQ(first.value(QStringLiteral("tone")).toString(), QStringLiteral("warning"));

  toasts.dismiss(first.value(QStringLiteral("id")));
  ASSERT_EQ(toasts.count(), 2);
  toasts.dismissAll();
  EXPECT_EQ(toasts.count(), 0);
  EXPECT_FALSE(toasts.visible());
}

TEST(ToastCenter, InfoAutoHidesAndEmptyToastsAreIgnored) {
  ToastCenter toasts(nullptr, 20, 0, 20, 4);
  toasts.warn(QString(), QString());
  toasts.error(QString(), QString());
  EXPECT_EQ(toasts.count(), 0);
  toasts.info(QStringLiteral("提示"), QStringLiteral("普通信息"));
  ASSERT_EQ(toasts.count(), 1);
  EXPECT_EQ(toasts.toasts().first().toMap().value(QStringLiteral("tone")).toString(),
            QStringLiteral("info"));
  spin(60);
  EXPECT_EQ(toasts.count(), 0);
}

TEST(DeviceIdentity, FastbootWithoutProductUsesExplicitUnknownLabel) {
  EXPECT_EQ(device_codename_display(QStringLiteral("alioth"), true),
            QStringLiteral("alioth"));
  EXPECT_EQ(device_codename_display(QString(), true),
            QStringLiteral("未知（fastboot）"));
  EXPECT_EQ(device_codename_display(QString(), false), QStringLiteral("—"));
}

TEST(DeviceIdentity, DeviceListLabelAlwaysKeepsTheSerial) {
  DeviceListModel model;
  DeviceRecord record;
  record.serial = QStringLiteral("SERIAL123");
  record.model = QStringLiteral("未知设备");
  record.codename = QStringLiteral("未知（fastboot）");
  record.stateToken = QStringLiteral("fastboot");
  record.stateLabel = QStringLiteral("Fastboot");
  record.tone = QStringLiteral("normal");
  record.fastboot = true;
  model.setRecords({record});
  ASSERT_EQ(model.rowCount(), 1);
  const QModelIndex index = model.index(0);
  EXPECT_EQ(model.data(index, DeviceListModel::SerialRole).toString(),
            QStringLiteral("SERIAL123"));
  EXPECT_EQ(model.data(index, DeviceListModel::CodenameRole).toString(),
            QStringLiteral("未知（fastboot）"));
  EXPECT_EQ(model.data(index, DeviceListModel::LabelRole).toString(),
            QStringLiteral("SERIAL123 · 未知设备 · Fastboot"));
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
