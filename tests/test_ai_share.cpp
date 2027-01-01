#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "ai/ai_official.h"
#include "ai/ai_recipe.h"
#include "ai/ai_share.h"
#include "core/sha256.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

const std::string kShareCode = "rc_" + std::string(22, 'A');
const std::string kReceiptCode = "dg_" + std::string(22, 'B');
const std::string kShaA =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const std::string kShaB =
    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

nlohmann::json shared_recipe_document(const std::string& foreign_path,
                                      const std::string& image_path,
                                      const std::string& sha) {
  return nlohmann::json{
      {"version", 1},
      {"id", "recipe-shared-1"},
      {"name", "K40 boot 替换"},
      {"note", "来自云端"},
      {"device", {{"model", "Redmi K40"}, {"codename", "alioth"}, {"build", ""}}},
      {"files", nlohmann::json::array({
                    {{"path", foreign_path}, {"sha256", sha}},
                })},
      {"steps", nlohmann::json::array({
                    {{"tool", "liuguang_backup"},
                     {"arguments", {{"partition", "boot"}}},
                     {"note", ""}},
                    {{"tool", "liuguang_flash"},
                     {"arguments",
                      {{"partition", "boot_a"}, {"image", image_path}}},
                     {"note", ""}},
                    {{"tool", "liuguang_reboot"},
                     {"arguments", {{"target", "system"}}},
                     {"note", ""}},
                })},
  };
}

}  // namespace

TEST(AiShare, CodesAreValidated) {
  EXPECT_TRUE(valid_share_code(kShareCode));
  EXPECT_TRUE(valid_share_code("  " + kShareCode + "\n"));
  EXPECT_TRUE(valid_receipt_code(kReceiptCode));
  EXPECT_FALSE(valid_share_code(kReceiptCode));
  EXPECT_FALSE(valid_receipt_code(kShareCode));
  EXPECT_FALSE(valid_share_code("rc_short"));
  EXPECT_FALSE(valid_share_code("rc_" + std::string(22, '!')));
  EXPECT_FALSE(valid_share_code(""));
  EXPECT_FALSE(valid_receipt_code("dg_" + std::string(21, 'a')));
  EXPECT_FALSE(valid_receipt_code("dg_" + std::string(22, '/') + "A"));
}

TEST(AiShare, ParsesShareResponses) {
  const std::string upload_body = nlohmann::json{
      {"share_code", kShareCode},
      {"name", "K40 boot 替换"},
      {"recipe_id", "recipe-1"},
      {"created_at", "2026-12-29T00:00:00.000Z"},
      {"expires_at", "2027-01-28T00:00:00.000Z"},
      {"size_bytes", 1234},
  }.dump();
  const RecipeShareUpload upload = parse_recipe_share_upload(upload_body);
  ASSERT_TRUE(upload.ok) << upload.error;
  EXPECT_EQ(upload.share_code, kShareCode);
  EXPECT_EQ(upload.name, "K40 boot 替换");
  EXPECT_EQ(upload.recipe_id, "recipe-1");
  EXPECT_EQ(upload.size_bytes, 1234);

  const nlohmann::json null_recipe_id = nlohmann::json::parse(upload_body);
  auto cleared = null_recipe_id;
  cleared["recipe_id"] = nullptr;
  const RecipeShareUpload no_id = parse_recipe_share_upload(cleared.dump());
  ASSERT_TRUE(no_id.ok) << no_id.error;
  EXPECT_FALSE(no_id.has_recipe_id);
  EXPECT_TRUE(no_id.recipe_id.empty());

  const std::string list_body = nlohmann::json{
      {"items",
       nlohmann::json::array({nlohmann::json{
           {"share_code", kShareCode},
           {"name", "K40 boot 替换"},
           {"recipe_id", "recipe-1"},
           {"created_at", "2026-12-29T00:00:00.000Z"},
           {"expires_at", "2027-01-28T00:00:00.000Z"},
           {"size_bytes", 1234},
           {"fetch_count", 2},
           {"last_fetched_at", "2026-12-29T01:00:00.000Z"},
       }})},
      {"limit", 100},
      {"max_upload_bytes", 262144},
  }.dump();
  const RecipeShareList list = parse_recipe_share_list(list_body);
  ASSERT_TRUE(list.ok) << list.error;
  ASSERT_EQ(list.items.size(), 1U);
  EXPECT_EQ(list.items[0].fetch_count, 2);
  EXPECT_EQ(list.items[0].last_fetched_at, "2026-12-29T01:00:00.000Z");
  EXPECT_EQ(list.limit, 100);
  EXPECT_EQ(list.max_upload_bytes, 262144);

  const auto recipe = shared_recipe_document("C:\\Users\\Other\\boot.img",
                                             "C:\\Users\\Other\\boot.img", kShaA);
  const std::string fetch_body = nlohmann::json{
      {"share_code", kShareCode},
      {"name", "K40 boot 替换"},
      {"recipe_id", "recipe-1"},
      {"created_at", "2026-12-29T00:00:00.000Z"},
      {"expires_at", "2027-01-28T00:00:00.000Z"},
      {"size_bytes", 1234},
      {"recipe", recipe},
  }.dump();
  const FetchedRecipeShare fetched = parse_fetched_recipe_share(fetch_body);
  ASSERT_TRUE(fetched.ok) << fetched.error;
  EXPECT_EQ(fetched.share_code, kShareCode);
  EXPECT_EQ(fetched.recipe.value("name", ""), "K40 boot 替换");

  const RecipeShareDelete deleted = parse_recipe_share_delete(nlohmann::json{
      {"deleted", true},
      {"share_code", kShareCode},
      {"deleted_at", "2026-12-29T02:00:00.000Z"},
  }.dump());
  ASSERT_TRUE(deleted.ok) << deleted.error;
  EXPECT_TRUE(deleted.deleted);

  const DiagnosticShareUpload diagnostic = parse_diagnostic_share_upload(
      nlohmann::json{{"receipt_code", kReceiptCode},
                     {"size_bytes", 42},
                     {"sha256", kShaB},
                     {"created_at", "2026-12-29T00:00:00.000Z"},
                     {"expires_at", "2027-01-05T00:00:00.000Z"}}
          .dump());
  ASSERT_TRUE(diagnostic.ok) << diagnostic.error;
  EXPECT_EQ(diagnostic.receipt_code, kReceiptCode);
  EXPECT_EQ(diagnostic.sha256, kShaB);
  EXPECT_EQ(diagnostic.size_bytes, 42);

  EXPECT_FALSE(parse_recipe_share_upload("not json").ok);
  EXPECT_FALSE(parse_recipe_share_upload(nlohmann::json{{"share_code", "rc_bad"}}.dump()).ok);
  EXPECT_FALSE(parse_recipe_share_list(nlohmann::json{{"items", 1}}.dump()).ok);
  EXPECT_FALSE(parse_fetched_recipe_share(
                   nlohmann::json{{"share_code", kShareCode},
                                  {"name", "n"},
                                  {"created_at", "c"},
                                  {"expires_at", "e"},
                                  {"recipe_id", nullptr}}
                       .dump())
                   .ok);
  EXPECT_FALSE(parse_recipe_share_delete(
                   nlohmann::json{{"deleted", false}, {"share_code", kShareCode}}
                       .dump())
                   .ok);
  EXPECT_FALSE(parse_diagnostic_share_upload(
                   nlohmann::json{{"receipt_code", kReceiptCode}, {"sha256", "zz"}}
                       .dump())
                   .ok);
}

TEST(AiShare, BuildsUploadBodyAndValidatesRecipe) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const std::string sha = ft::core::sha256_hex("boot-image-data");

  Recipe recipe;
  recipe.version = 1;
  recipe.name = "K40 boot 替换";
  recipe.note = "备注";
  recipe.device.model = "Redmi K40";
  recipe.files.push_back({image.string(), sha});
  RecipeStep flash;
  flash.tool = "liuguang_flash";
  flash.arguments = {{"partition", "boot_a"}, {"image", image.string()}};
  recipe.steps.push_back(flash);

  const ShareBodyResult body = build_recipe_share_body(recipe);
  ASSERT_TRUE(body.ok) << body.error;
  const nlohmann::json document = nlohmann::json::parse(body.body);
  EXPECT_EQ(document.value("version", 0), 1);
  EXPECT_EQ(document["files"][0]["path"].get<std::string>(), image.string());
  EXPECT_EQ(document["steps"][0]["tool"].get<std::string>(), "liuguang_flash");

  Recipe invalid = recipe;
  invalid.steps[0].tool = "bash";
  const ShareBodyResult rejected = build_recipe_share_body(invalid);
  EXPECT_FALSE(rejected.ok);
  EXPECT_NE(rejected.error.find("白名单"), std::string::npos);
}

TEST(AiShare, BindsSharedRecipeFilesBySha) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const std::string sha = ft::core::sha256_hex("boot-image-data");
  const std::string foreign = "/other/machine/boot.img";
  const nlohmann::json document = shared_recipe_document(foreign, foreign, sha);

  const RecipeLoadResult lenient = read_shared_recipe(document.dump());
  ASSERT_TRUE(lenient.ok) << lenient.error;
  EXPECT_EQ(lenient.recipe.files[0].path, foreign);

  SharedRecipeBindResult bound =
      bind_shared_recipe_files(document, {{sha, image.string()}});
  ASSERT_TRUE(bound.ok) << bound.error;
  EXPECT_TRUE(bound.recipe.id.empty());
  EXPECT_EQ(bound.recipe.files[0].path, image.string());
  EXPECT_EQ(bound.recipe.steps[1].arguments.value("image", ""), image.string());
  EXPECT_TRUE(validate_recipe(bound.recipe).ok);

  const Paths paths = Paths::for_data_dir(dir.path / "data");
  const RecipeOperationResult saved = save_recipe(paths, bound.recipe);
  ASSERT_TRUE(saved.ok) << saved.error;
  EXPECT_FALSE(saved.recipe.id.empty());
  const RecipeLoadResult loaded = load_recipe(paths, saved.recipe.id);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_EQ(loaded.recipe.files[0].path, image.string());
  EXPECT_EQ(loaded.recipe.steps.size(), 3U);
}

TEST(AiShare, RejectsUnboundOrMismatchedSharedFiles) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const std::filesystem::path other = dir.path / "other.img";
  ft::test::write_text(other, "different-image");
  const std::string sha = ft::core::sha256_hex("boot-image-data");
  const std::string foreign = "/other/machine/boot.img";
  const nlohmann::json document = shared_recipe_document(foreign, foreign, sha);

  const SharedRecipeBindResult missing =
      bind_shared_recipe_files(document, {});
  EXPECT_FALSE(missing.ok);
  EXPECT_NE(missing.error.find("SHA-256"), std::string::npos);

  const SharedRecipeBindResult mismatch =
      bind_shared_recipe_files(document, {{sha, other.string()}});
  EXPECT_FALSE(mismatch.ok);
  EXPECT_NE(mismatch.error.find("不一致"), std::string::npos);

  const nlohmann::json unknown_image = shared_recipe_document(
      foreign, "/other/machine/not-listed.img", sha);
  const SharedRecipeBindResult orphan =
      bind_shared_recipe_files(unknown_image, {{sha, image.string()}});
  EXPECT_FALSE(orphan.ok);
  EXPECT_NE(orphan.error.find("不在配方 files 中"), std::string::npos);

  const RecipeLoadResult malformed = read_shared_recipe("not json");
  EXPECT_FALSE(malformed.ok);
  EXPECT_FALSE(read_shared_recipe(
                   nlohmann::json{{"version", 1},
                                  {"name", "n"},
                                  {"files", nlohmann::json::array()}}
                       .dump())
                   .ok);
}

TEST(AiShare, DiagnosticUploadChecksSizeAndZipHeader) {
  ft::test::TempDir dir;
  const std::string content = std::string("PK\x03\x04", 4) + "diagnostic-body";
  const std::filesystem::path zip = dir.path / "diagnostics.zip";
  ft::test::write_text(zip, content);
  const DiagnosticUploadBody body = read_diagnostic_upload(zip);
  ASSERT_TRUE(body.ok) << body.error;
  EXPECT_EQ(body.data, content);
  EXPECT_EQ(body.sha256, ft::core::sha256_hex(content));

  const std::filesystem::path not_zip = dir.path / "not.zip";
  ft::test::write_text(not_zip, "plain text");
  const DiagnosticUploadBody rejected = read_diagnostic_upload(not_zip);
  EXPECT_FALSE(rejected.ok);
  EXPECT_NE(rejected.error.find("ZIP"), std::string::npos);

  const std::filesystem::path empty = dir.path / "empty.zip";
  ft::test::write_text(empty, "");
  EXPECT_FALSE(read_diagnostic_upload(empty).ok);
  EXPECT_FALSE(read_diagnostic_upload(dir.path / "missing.zip").ok);

  const std::filesystem::path large = dir.path / "large.zip";
  std::string large_content(kMaxDiagnosticShareBytes + 1, 'x');
  large_content[0] = 'P';
  large_content[1] = 'K';
  large_content[2] = '\x03';
  large_content[3] = '\x04';
  ft::test::write_text(large, large_content);
  const DiagnosticUploadBody too_large = read_diagnostic_upload(large);
  EXPECT_FALSE(too_large.ok);
  EXPECT_NE(too_large.error.find("5 MiB"), std::string::npos);
}

TEST(AiShare, DescribesShareApiErrors) {
  const std::string login_body =
      R"({"error":{"message":"每日使用需先登录 GitHub","type":"authentication_error","code":"login_required"}})";
  const ApiError login = parse_api_error(403, login_body);
  EXPECT_TRUE(is_login_required(login));
  const std::string login_text = describe_api_error(login);
  EXPECT_NE(login_text.find("每日使用需先登录"), std::string::npos);
  EXPECT_NE(login_text.find("GitHub"), std::string::npos);

  const ApiError not_owner = parse_api_error(
      403, R"({"error":{"code":"not_owner","message":"not owner"}})");
  EXPECT_NE(describe_api_error(not_owner).find("只能删除自己"), std::string::npos);

  const ApiError recipe_missing =
      parse_api_error(404, R"({"error":{"code":"recipe_not_found","message":"gone"}})");
  EXPECT_NE(describe_api_error(recipe_missing).find("分享码不存在或已过期"),
            std::string::npos);

  const ApiError diagnostic_missing = parse_api_error(
      404, R"({"error":{"code":"diagnostic_not_found","message":"gone"}})");
  EXPECT_NE(describe_api_error(diagnostic_missing).find("回执码不存在或已过期"),
            std::string::npos);

  const ApiError invalid_recipe = parse_api_error(
      400, R"({"error":{"code":"invalid_recipe","message":"name 不能为空"}})");
  const std::string invalid_recipe_text = describe_api_error(invalid_recipe);
  EXPECT_NE(invalid_recipe_text.find("配方校验失败"), std::string::npos);
  EXPECT_NE(invalid_recipe_text.find("name 不能为空"), std::string::npos);

  const ApiError too_large = parse_api_error(
      413,
      R"({"error":{"code":"request_too_large","message":"too big","limit":262144}})");
  const std::string too_large_text = describe_api_error(too_large);
  EXPECT_NE(too_large_text.find("大小上限"), std::string::npos);
  EXPECT_NE(too_large_text.find("262144"), std::string::npos);

  const ApiError limit = parse_api_error(
      429,
      R"({"error":{"code":"share_limit_exceeded","scope":"recipe_active","limit":100,"used":100,"remaining":0}})");
  const std::string limit_text = describe_api_error(limit);
  EXPECT_NE(limit_text.find("活跃配方分享数量已达上限"), std::string::npos);
  EXPECT_NE(limit_text.find("100"), std::string::npos);

  const ApiError rate = parse_api_error(
      429,
      R"({"error":{"code":"share_rate_limit_exceeded","scope":"recipe_fetch","limit":300,"used":300,"resets_at":"2026-12-30T16:00:00.000Z"}})",
      std::optional<long long>(60));
  const std::string rate_text = describe_api_error(rate);
  EXPECT_NE(rate_text.find("分享码读取次数已达上限"), std::string::npos);
  EXPECT_NE(rate_text.find("2026-12-30T16:00:00.000Z"), std::string::npos);
  EXPECT_NE(rate_text.find("Retry-After 60 秒"), std::string::npos);

  const ApiError diag_rate = parse_api_error(
      429,
      R"({"error":{"code":"share_rate_limit_exceeded","scope":"diagnostic_fetch","limit":60,"used":60,"resets_at":"2026-12-30T16:00:00.000Z"}})");
  EXPECT_NE(describe_api_error(diag_rate).find("回执码读取次数已达上限"), std::string::npos);

  const ApiError invalid_zip =
      parse_api_error(400, R"({"error":{"code":"invalid_zip","message":"bad zip"}})");
  EXPECT_NE(describe_api_error(invalid_zip).find("ZIP"), std::string::npos);

  const ApiError method =
      parse_api_error(405, R"({"error":{"code":"method_not_allowed","message":"nope"}})");
  EXPECT_NE(describe_api_error(method).find("method_not_allowed"), std::string::npos);
}
