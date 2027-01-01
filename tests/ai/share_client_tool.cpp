#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTextStream>
#include <QThread>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "ai/ai_recipe.h"
#include "ai/ai_share.h"
#include "ai/ai_paths.h"
#include "core/sha256.h"
#include "gui/ai_official_client.h"

namespace {

bool wait_until(const std::function<bool()>& predicate, int timeout_ms) {
  QElapsedTimer timer;
  timer.start();
  while (!predicate()) {
    if (timer.elapsed() > timeout_ms) {
      return false;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(10);
  }
  return true;
}

int fail_step(const QString& message) {
  QTextStream(stderr) << "ai-share-smoke: " << message << '\n';
  return 1;
}

bool write_state(QNetworkAccessManager& network, const QString& origin,
                 const QJsonObject& state) {
  QNetworkRequest request{QUrl(origin + QStringLiteral("/__mock/state"))};
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  QNetworkReply* reply = network.post(
      request, QJsonDocument(state).toJson(QJsonDocument::Compact));
  QEventLoop loop;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  if (!reply->isFinished()) {
    loop.exec();
  }
  const int status =
      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  reply->deleteLater();
  if (status != 200) {
    QTextStream(stderr) << "ai-share-smoke: mock control HTTP " << status << '\n';
    return false;
  }
  return true;
}

struct ShareOutcome {
  bool done = false;
  bool ok = false;
  QString error;
  QString operation;
  QVariantMap payload;
};

int run(const QString& base_url, const QString& data_dir) {
  const QString origin =
      QString::fromStdString(ft::ai::official_origin(base_url.toStdString()));
  const ft::ai::Paths paths =
      ft::ai::Paths::for_data_dir(std::filesystem::path(data_dir.toStdString()));
  ft::gui::OfficialClient client(paths, base_url);
  QNetworkAccessManager control;

  ShareOutcome last;
  QObject::connect(
      &client, &ft::gui::OfficialClient::shareOperationFinished,
      [&last](const QString& operation, bool ok, const QString& error,
              const QVariantMap& payload) {
        last.done = true;
        last.ok = ok;
        last.error = error;
        last.operation = operation;
        last.payload = payload;
      });
  auto call = [&](const QString& operation, const std::function<void()>& fn) {
    last = {};
    fn();
    if (!wait_until([&] { return last.done; }, 15000)) {
      last = {};
      last.error = QStringLiteral("等待云端分享结果超时（%1）").arg(operation);
      return last;
    }
    if (last.operation != operation) {
      const QString actual = last.operation;
      last.ok = false;
      last.error = QStringLiteral("回调操作名不符合预期：%1 != %2").arg(actual, operation);
    }
    return last;
  };

  // Device registration: a share upload with no token registers first.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("github_bound"), false},
                               {QStringLiteral("share_force_limit_scope"), ""},
                               {QStringLiteral("share_force_rate_scope"), ""}})) {
    return fail_step(QStringLiteral("无法初始化 mock 状态"));
  }

  // A local recipe body built by the same ft_ai code as the GUI.
  const std::filesystem::path image = paths.ai_dir() / "smoke-boot.img";
  QDir().mkpath(QString::fromStdString(image.parent_path().string()));
  {
    QFile file(QString::fromStdString(image.string()));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write("smoke-boot-image", 16) != 16) {
      return fail_step(QStringLiteral("无法写入临时镜像文件"));
    }
  }
  ft::ai::Recipe recipe;
  recipe.version = 1;
  recipe.id = "recipe-smoke-1";
  recipe.name = "Mock 云端配方";
  recipe.note = "smoke";
  recipe.device.model = "Redmi K40";
  recipe.device.codename = "alioth";
  recipe.files.push_back({image.string(), ft::core::sha256_hex("smoke-boot-image")});
  ft::ai::RecipeStep flash;
  flash.tool = "liuguang_flash";
  flash.arguments = {{"partition", "boot_a"}, {"image", image.string()}};
  recipe.steps.push_back(flash);
  const ft::ai::ShareBodyResult body = ft::ai::build_recipe_share_body(recipe);
  if (!body.ok) {
    return fail_step(QStringLiteral("无法生成配方分享请求体：") +
                     QString::fromStdString(body.error));
  }
  const QString recipe_json = QString::fromStdString(body.body);

  // Unbound device: upload is rejected with login_required guidance; the list
  // returns an empty array without error.
  ShareOutcome unbound_upload =
      call(QStringLiteral("upload_recipe"),
           [&] { client.uploadRecipeShare(recipe_json); });
  if (unbound_upload.ok || !unbound_upload.error.contains(QStringLiteral("每日使用需先登录")) ||
      !unbound_upload.error.contains(QStringLiteral("login_required"))) {
    return fail_step(QStringLiteral("未绑定上传未返回 login_required 提示：") +
                     unbound_upload.error);
  }
  if (!client.hasToken()) {
    return fail_step(QStringLiteral("无设备 token 时上传没有先注册设备"));
  }
  ShareOutcome unbound_list =
      call(QStringLiteral("list_recipes"), [&] { client.listRecipeShares(); });
  if (!unbound_list.ok || !unbound_list.payload.value(QStringLiteral("items")).toList().isEmpty()) {
    return fail_step(QStringLiteral("未绑定列表应为空：") + unbound_list.error);
  }
  QTextStream(stdout) << "ai-share-smoke: unbound upload rejected, list empty\n";

  if (!write_state(control, origin, QJsonObject{{QStringLiteral("github_bound"), true}})) {
    return 1;
  }

  // Upload, list, fetch by code, delete, then fetch/delete again for 404.
  ShareOutcome upload =
      call(QStringLiteral("upload_recipe"),
           [&] { client.uploadRecipeShare(recipe_json); });
  if (!upload.ok) {
    return fail_step(QStringLiteral("上传配方失败：") + upload.error);
  }
  const QString share_code = upload.payload.value(QStringLiteral("shareCode")).toString();
  if (!ft::ai::valid_share_code(share_code.toStdString()) ||
      upload.payload.value(QStringLiteral("name")).toString() != QStringLiteral("Mock 云端配方") ||
      upload.payload.value(QStringLiteral("sizeBytes")).toLongLong() !=
          static_cast<qlonglong>(body.body.size())) {
    return fail_step(QStringLiteral("上传响应字段不符合预期：") + share_code);
  }
  QTextStream(stdout) << "ai-share-smoke: upload ok (" << share_code << ")\n";

  ShareOutcome list =
      call(QStringLiteral("list_recipes"), [&] { client.listRecipeShares(); });
  const QVariantList items = list.payload.value(QStringLiteral("items")).toList();
  if (!list.ok || items.size() != 1 ||
      items[0].toMap().value(QStringLiteral("shareCode")).toString() != share_code) {
    return fail_step(QStringLiteral("分享列表不符合预期：") + list.error);
  }
  QTextStream(stdout) << "ai-share-smoke: list ok\n";

  ShareOutcome fetch =
      call(QStringLiteral("fetch_recipe"), [&] { client.fetchSharedRecipe(share_code); });
  if (!fetch.ok ||
      fetch.payload.value(QStringLiteral("recipeJson")).toString().isEmpty() ||
      fetch.payload.value(QStringLiteral("shareCode")).toString() != share_code) {
    return fail_step(QStringLiteral("按分享码获取失败：") + fetch.error);
  }
  const nlohmann::json fetched_doc = nlohmann::json::parse(
      fetch.payload.value(QStringLiteral("recipeJson")).toString().toStdString());
  if (fetched_doc.value("name", "") != "Mock 云端配方") {
    return fail_step(QStringLiteral("按分享码获取的配方内容不正确"));
  }
  QTextStream(stdout) << "ai-share-smoke: fetch ok\n";

  ShareOutcome fetched_missing = call(
      QStringLiteral("fetch_recipe"),
      [&] { client.fetchSharedRecipe(QStringLiteral("rc_") + QString(22, 'Z')); });
  if (fetched_missing.ok ||
      !fetched_missing.error.contains(QStringLiteral("分享码不存在或已过期")) ||
      !fetched_missing.error.contains(QStringLiteral("recipe_not_found"))) {
    return fail_step(QStringLiteral("不存在的分享码错误提示不符合预期：") +
                     fetched_missing.error);
  }
  ShareOutcome invalid_code =
      call(QStringLiteral("fetch_recipe"),
           [&] { client.fetchSharedRecipe(QStringLiteral("rc_bad")); });
  if (invalid_code.ok || !invalid_code.error.contains(QStringLiteral("分享码格式无效"))) {
    return fail_step(QStringLiteral("非法分享码未被本地拦截：") + invalid_code.error);
  }

  ShareOutcome removed =
      call(QStringLiteral("delete_recipe"), [&] { client.deleteRecipeShare(share_code); });
  if (!removed.ok || !removed.payload.value(QStringLiteral("deleted")).toBool() ||
      removed.payload.value(QStringLiteral("shareCode")).toString() != share_code) {
    return fail_step(QStringLiteral("删除分享失败：") + removed.error);
  }
  ShareOutcome removed_again =
      call(QStringLiteral("delete_recipe"), [&] { client.deleteRecipeShare(share_code); });
  if (removed_again.ok ||
      !removed_again.error.contains(QStringLiteral("分享码不存在或已过期"))) {
    return fail_step(QStringLiteral("重复删除错误提示不符合预期：") + removed_again.error);
  }
  ShareOutcome list_after =
      call(QStringLiteral("list_recipes"), [&] { client.listRecipeShares(); });
  if (!list_after.ok ||
      !list_after.payload.value(QStringLiteral("items")).toList().isEmpty()) {
    return fail_step(QStringLiteral("删除后列表不为空"));
  }
  QTextStream(stdout) << "ai-share-smoke: delete + 404 ok\n";

  // Diagnostics upload / fetch by receipt.
  const std::filesystem::path zip_path = paths.ai_dir() / "smoke-diagnostics.zip";
  const QByteArray zip_bytes = QByteArrayLiteral("PK\x03\x04") + QByteArrayLiteral("smoke-zip-body");
  {
    QFile file(QString::fromStdString(zip_path.string()));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write(zip_bytes) != zip_bytes.size()) {
      return fail_step(QStringLiteral("无法写入临时诊断包"));
    }
  }
  ShareOutcome upload_diag =
      call(QStringLiteral("upload_diagnostics"),
           [&] { client.uploadDiagnosticShare(QString::fromStdString(zip_path.string())); });
  if (!upload_diag.ok) {
    return fail_step(QStringLiteral("上传诊断包失败：") + upload_diag.error);
  }
  const QString receipt = upload_diag.payload.value(QStringLiteral("receiptCode")).toString();
  if (!ft::ai::valid_receipt_code(receipt.toStdString()) ||
      upload_diag.payload.value(QStringLiteral("sizeBytes")).toLongLong() !=
          static_cast<qlonglong>(zip_bytes.size()) ||
      upload_diag.payload.value(QStringLiteral("sha256")).toString().size() != 64) {
    return fail_step(QStringLiteral("诊断包上传响应字段不符合预期"));
  }
  const std::filesystem::path saved_path = paths.ai_dir() / "downloaded-diagnostics.zip";
  ShareOutcome fetch_diag =
      call(QStringLiteral("fetch_diagnostics"),
           [&] {
             client.fetchDiagnosticShare(QString::fromStdString(receipt.toStdString()),
                                         QString::fromStdString(saved_path.string()));
           });
  if (!fetch_diag.ok) {
    return fail_step(QStringLiteral("按回执码下载失败：") + fetch_diag.error);
  }
  QFile saved(QString::fromStdString(saved_path.string()));
  if (!saved.open(QIODevice::ReadOnly) || saved.readAll() != zip_bytes) {
    return fail_step(QStringLiteral("下载的诊断包内容与原文件不一致"));
  }
  ShareOutcome diag_missing = call(
      QStringLiteral("fetch_diagnostics"),
      [&] {
        client.fetchDiagnosticShare(QStringLiteral("dg_") + QString(22, 'Z'),
                                    QString::fromStdString((paths.ai_dir() / "x.zip").string()));
      });
  if (diag_missing.ok ||
      !diag_missing.error.contains(QStringLiteral("回执码不存在或已过期")) ||
      !diag_missing.error.contains(QStringLiteral("diagnostic_not_found"))) {
    return fail_step(QStringLiteral("不存在的回执码错误提示不符合预期：") + diag_missing.error);
  }
  ShareOutcome bad_zip =
      call(QStringLiteral("upload_diagnostics"),
           [&] {
             const std::filesystem::path plain = paths.ai_dir() / "not-a-zip.txt";
             QFile plain_file(QString::fromStdString(plain.string()));
             if (plain_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
               plain_file.write("plain text");
               plain_file.close();
             }
             client.uploadDiagnosticShare(QString::fromStdString(plain.string()));
           });
  if (bad_zip.ok || !bad_zip.error.contains(QStringLiteral("ZIP"))) {
    return fail_step(QStringLiteral("非 ZIP 诊断包未被本地拦截：") + bad_zip.error);
  }
  ShareOutcome bad_receipt =
      call(QStringLiteral("fetch_diagnostics"),
           [&] { client.fetchDiagnosticShare(QStringLiteral("dg_bad"), QStringLiteral("/tmp/x.zip")); });
  if (bad_receipt.ok || !bad_receipt.error.contains(QStringLiteral("回执码格式无效"))) {
    return fail_step(QStringLiteral("非法回执码未被本地拦截：") + bad_receipt.error);
  }
  QTextStream(stdout) << "ai-share-smoke: diagnostics upload/fetch ok (" << receipt << ")\n";

  // 429 rate limit / active limit messages.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("share_force_rate_scope"),
                                QStringLiteral("diagnostic_upload")}})) {
    return 1;
  }
  ShareOutcome rate_limited =
      call(QStringLiteral("upload_diagnostics"),
           [&] { client.uploadDiagnosticShare(QString::fromStdString(zip_path.string())); });
  if (rate_limited.ok ||
      !rate_limited.error.contains(QStringLiteral("今日诊断包上传次数已达上限")) ||
      !rate_limited.error.contains(QStringLiteral("share_rate_limit_exceeded")) ||
      !rate_limited.error.contains(QStringLiteral("Retry-After 60 秒")) ||
      !rate_limited.error.contains(QStringLiteral("2026-12-30T16:00:00.000Z"))) {
    return fail_step(QStringLiteral("429 传次数错误提示不符合预期：") + rate_limited.error);
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("share_force_rate_scope"), QString()},
                               {QStringLiteral("share_force_limit_scope"),
                                QStringLiteral("diagnostic_upload")}})) {
    return 1;
  }
  ShareOutcome limit_hit =
      call(QStringLiteral("upload_diagnostics"),
           [&] { client.uploadDiagnosticShare(QString::fromStdString(zip_path.string())); });
  if (limit_hit.ok ||
      !limit_hit.error.contains(QStringLiteral("活跃诊断包分享数量已达上限")) ||
      !limit_hit.error.contains(QStringLiteral("share_limit_exceeded"))) {
    return fail_step(QStringLiteral("429 活跃上限错误提示不符合预期：") + limit_hit.error);
  }
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("share_force_limit_scope"), QString()}})) {
    return 1;
  }
  QTextStream(stdout) << "ai-share-smoke: 429 limit/rate messages ok\n";

  // Invalid token -> 401 guidance and tokenInvalid state.
  if (!write_state(control, origin,
                   QJsonObject{{QStringLiteral("invalidate_tokens"), true}})) {
    return 1;
  }
  ShareOutcome invalid_token =
      call(QStringLiteral("upload_recipe"),
           [&] { client.uploadRecipeShare(recipe_json); });
  if (invalid_token.ok ||
      !invalid_token.error.contains(QStringLiteral("官方设备令牌已失效")) ||
      !client.tokenInvalid()) {
    return fail_step(QStringLiteral("401 未标记设备令牌失效：") + invalid_token.error);
  }
  QTextStream(stdout) << "ai-share-smoke: 401 invalid_api_key guidance ok\n";

  QTextStream(stdout) << "ai-share-smoke: ALL OK\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  QString base_url;
  QString data_dir;
  for (int index = 1; index < argc; ++index) {
    const QString arg = QString::fromLocal8Bit(argv[index]);
    if (arg == QLatin1String("--base-url") && index + 1 < argc) {
      base_url = QString::fromLocal8Bit(argv[++index]);
    } else if (arg == QLatin1String("--data-dir") && index + 1 < argc) {
      data_dir = QString::fromLocal8Bit(argv[++index]);
    }
  }
  if (base_url.isEmpty() || data_dir.isEmpty()) {
    QTextStream(stderr) << "用法：ft_ai_share_smoke --base-url URL --data-dir DIR\n";
    return 2;
  }
  return run(base_url, data_dir);
}
