#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "ai/ai_recipe.h"
#include "core/sha256.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

Paths test_paths(const ft::test::TempDir& dir) {
  return Paths::for_data_dir(dir.path);
}

std::string file_sha(const std::filesystem::path& path) {
  const auto fingerprint = ft::core::fingerprint_file(path);
  return fingerprint.ok() ? fingerprint.value().sha256 : std::string();
}

DeviceSnapshot k40_snapshot() {
  DeviceSnapshot snapshot;
  snapshot.connected = true;
  snapshot.serial = "ff4a1341";
  snapshot.model = "Redmi K40";
  snapshot.codename = "alioth";
  snapshot.build = "OS1.0.10.0.TKHCNXM";
  snapshot.ab_slot = "b";
  snapshot.mode = "fastboot";
  return snapshot;
}

Recipe valid_recipe(const std::filesystem::path& image, const DeviceSnapshot& snapshot) {
  Recipe recipe;
  recipe.name = "K40 boot 替换";
  recipe.note = "仅用于测试";
  recipe.device.model = snapshot.model;
  recipe.device.codename = snapshot.codename;
  recipe.device.build = snapshot.build;
  recipe.files.push_back({image.string(), file_sha(image)});
  RecipeStep backup;
  backup.tool = "liuguang_backup";
  backup.arguments = {{"partition", "boot"}};
  RecipeStep flash;
  flash.tool = "liuguang_flash";
  flash.arguments = {{"partition", "boot_a"}, {"image", image.string()}};
  RecipeStep reboot;
  reboot.tool = "liuguang_reboot";
  reboot.arguments = {{"target", "system"}};
  recipe.steps = {backup, flash, reboot};
  return recipe;
}

}  // namespace

TEST(AiRecipe, ParsesAndRoundTripsVersionedSchema) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(image, snapshot);

  const nlohmann::json document = recipe_to_json(recipe);
  EXPECT_EQ(document.value("version", 0), 1);
  EXPECT_EQ(document["steps"].size(), 3U);
  EXPECT_EQ(document["files"][0]["sha256"].get<std::string>(), file_sha(image));

  const RecipeLoadResult parsed = recipe_from_json(document);
  ASSERT_TRUE(parsed.ok) << parsed.error;
  EXPECT_EQ(parsed.recipe.name, recipe.name);
  EXPECT_EQ(parsed.recipe.steps.size(), recipe.steps.size());
  EXPECT_EQ(parsed.recipe.steps[1].arguments.value("partition", ""), "boot_a");
  EXPECT_EQ(parsed.recipe.files[0].sha256, file_sha(image));

  const RecipeOperationResult saved = save_recipe(test_paths(dir), parsed.recipe);
  ASSERT_TRUE(saved.ok) << saved.error;
  EXPECT_FALSE(saved.recipe.id.empty());
  const RecipeLoadResult loaded = load_recipe(test_paths(dir), saved.recipe.id);
  ASSERT_TRUE(loaded.ok) << loaded.error;
  EXPECT_EQ(loaded.recipe.name, recipe.name);
  EXPECT_EQ(load_recipes(test_paths(dir)).size(), 1U);
}

TEST(AiRecipe, RejectsToolsOutsideTheWhitelist) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  Recipe recipe = valid_recipe(image, k40_snapshot());
  recipe.steps[0].tool = "bash";
  recipe.steps[0].arguments = {{"command", "rm -rf /"}};
  const RecipeValidation invalid = validate_recipe(recipe);
  EXPECT_FALSE(invalid.ok);
  EXPECT_NE(invalid.error.find("白名单"), std::string::npos);
  EXPECT_FALSE(is_recipe_tool_allowed("bash"));
  EXPECT_TRUE(is_recipe_tool_allowed("liuguang_flash"));
  EXPECT_FALSE(is_recipe_tool_allowed("liuguang_device_state"));
}

TEST(AiRecipe, RejectsMissingHashesRelativePathsAndUnknownArguments) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  Recipe recipe = valid_recipe(image, k40_snapshot());
  recipe.files.clear();
  EXPECT_FALSE(validate_recipe(recipe).ok);

  recipe = valid_recipe(image, k40_snapshot());
  recipe.files[0].path = "boot.img";
  EXPECT_FALSE(validate_recipe(recipe).ok);

  recipe = valid_recipe(image, k40_snapshot());
  recipe.steps[1].arguments["extra"] = true;
  EXPECT_FALSE(validate_recipe(recipe).ok);

  recipe = valid_recipe(image, k40_snapshot());
  recipe.steps[2].arguments["target"] = "edl";
  EXPECT_FALSE(validate_recipe(recipe).ok);

  recipe = valid_recipe(image, k40_snapshot());
  recipe.version = 2;
  EXPECT_FALSE(validate_recipe(recipe).ok);
}

TEST(AiRecipe, PlaybackChecksDeviceMatchAndFileSha256) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(image, snapshot);

  RecipePlaybackCheck check = check_recipe_playback(recipe, snapshot);
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.error.empty());
  EXPECT_TRUE(check.device_ok);
  EXPECT_TRUE(check.device_error.empty());
  EXPECT_TRUE(check.warnings.empty());
  ASSERT_EQ(check.files.size(), 1U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_TRUE(check.files[0].matched);
  EXPECT_FALSE(check.files[0].overridden);
  EXPECT_EQ(check.files[0].recipe_path, image.string());
  EXPECT_EQ(check.files[0].path, image.string());
  EXPECT_TRUE(check.files[0].warning.empty());
  EXPECT_TRUE(check.files[0].error.empty());
  EXPECT_EQ(check.files[0].actual_sha256, check.files[0].expected_sha256);

  snapshot.build = "OTHER-BUILD";
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("构建不匹配"), std::string::npos);
  EXPECT_NE(check.error.find("构建不匹配"), std::string::npos);
  ASSERT_EQ(check.files.size(), 1U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_TRUE(check.files[0].matched);

  snapshot.build.clear();
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("无法确认机型匹配"), std::string::npos);
  EXPECT_NE(check.error.find("无法确认机型匹配"), std::string::npos);
  EXPECT_EQ(check.error.find("不匹配"), std::string::npos);

  snapshot = k40_snapshot();
  snapshot.model.clear();
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.error.find("无法确认机型匹配"), std::string::npos);
  EXPECT_EQ(check.error.find("不匹配"), std::string::npos);

  snapshot = k40_snapshot();
  snapshot.codename.clear();
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.error.find("无法确认机型匹配"), std::string::npos);
  EXPECT_EQ(check.error.find("不匹配"), std::string::npos);

  snapshot = k40_snapshot();
  snapshot.connected = false;
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("没有已选设备"), std::string::npos);
  EXPECT_NE(check.error.find("没有已选设备"), std::string::npos);
}

TEST(AiRecipe, PlaybackTreatsShaMismatchAsNonBlockingWarning) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(image, snapshot);
  ft::test::write_text(image, "different-content");
  const RecipePlaybackCheck check = check_recipe_playback(recipe, snapshot);
  EXPECT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.error.empty());
  EXPECT_TRUE(check.device_ok);
  EXPECT_TRUE(check.device_error.empty());
  ASSERT_EQ(check.files.size(), 1U);
  const RecipeFileCheck& file = check.files[0];
  EXPECT_TRUE(file.ok);
  EXPECT_FALSE(file.matched);
  EXPECT_FALSE(file.overridden);
  EXPECT_EQ(file.recipe_path, image.string());
  EXPECT_EQ(file.path, image.string());
  EXPECT_TRUE(file.error.empty());
  EXPECT_NE(file.warning.find("SHA-256"), std::string::npos);
  EXPECT_FALSE(file.actual_sha256.empty());
  EXPECT_EQ(file.actual_sha256, file_sha(image));
  EXPECT_NE(file.actual_sha256, recipe.files[0].sha256);
  EXPECT_GT(file.size, 0U);
  ASSERT_EQ(check.warnings.size(), 1U);
  EXPECT_NE(check.warnings[0].find("SHA-256"), std::string::npos);
  EXPECT_NE(check.warnings[0].find(image.string()), std::string::npos);
}

TEST(AiRecipe, PlaybackCombinesDeviceErrorsWithFileWarnings) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(image, snapshot);
  ft::test::write_text(image, "drifted-again");
  snapshot.build = "OTHER-BUILD";

  const RecipePlaybackCheck check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("构建不匹配"), std::string::npos);
  EXPECT_NE(check.error.find("构建不匹配"), std::string::npos);
  EXPECT_EQ(check.error.find("SHA-256"), std::string::npos);
  ASSERT_EQ(check.files.size(), 1U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_FALSE(check.files[0].matched);
  EXPECT_FALSE(check.files[0].warning.empty());
  ASSERT_EQ(check.warnings.size(), 1U);
  EXPECT_NE(check.warnings[0].find("SHA-256"), std::string::npos);
}

TEST(AiRecipe, PlaybackSkipsFileVerificationForDeviceOnlyPreflight) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(image, snapshot);

  RecipePlaybackCheck check = check_recipe_playback(recipe, snapshot, false);
  ASSERT_TRUE(check.ok) << check.error;
  ASSERT_EQ(check.files.size(), 1U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_FALSE(check.files[0].matched);
  EXPECT_FALSE(check.files[0].overridden);
  EXPECT_TRUE(check.files[0].warning.empty());
  EXPECT_TRUE(check.files[0].error.empty());
  EXPECT_TRUE(check.warnings.empty());

  // Device-only pre-flight never touches file content, even when it is gone.
  std::filesystem::remove(image);
  check = check_recipe_playback(recipe, snapshot, false);
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_TRUE(check.files[0].error.empty());
  EXPECT_TRUE(check.warnings.empty());
}

TEST(AiRecipe, CheckRecipeFileReportsDriftAsWarningAndBlocksMissingFiles) {
  ft::test::TempDir dir;
  const std::filesystem::path original = dir.path / "boot.img";
  const std::filesystem::path other = dir.path / "other.img";
  ft::test::write_text(original, "boot-image-data");
  ft::test::write_text(other, "different-content");
  const RecipeFile file{original.string(), file_sha(original)};

  RecipeFileCheck check = check_recipe_file(file);
  EXPECT_TRUE(check.ok);
  EXPECT_TRUE(check.matched);
  EXPECT_FALSE(check.overridden);
  EXPECT_EQ(check.recipe_path, original.string());
  EXPECT_EQ(check.path, original.string());
  EXPECT_EQ(check.expected_sha256, file_sha(original));
  EXPECT_EQ(check.actual_sha256, file_sha(original));
  EXPECT_EQ(check.size, std::filesystem::file_size(original));
  EXPECT_TRUE(check.warning.empty());
  EXPECT_TRUE(check.error.empty());

  check = check_recipe_file(file, other.string());
  EXPECT_TRUE(check.ok);
  EXPECT_FALSE(check.matched);
  EXPECT_TRUE(check.overridden);
  EXPECT_EQ(check.recipe_path, original.string());
  EXPECT_EQ(check.path, other.string());
  EXPECT_EQ(check.actual_sha256, file_sha(other));
  EXPECT_EQ(check.size, std::filesystem::file_size(other));
  EXPECT_NE(check.warning.find("SHA-256"), std::string::npos);
  EXPECT_TRUE(check.error.empty());

  const std::filesystem::path missing = dir.path / "missing.img";
  check = check_recipe_file(file, missing.string());
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.matched);
  EXPECT_TRUE(check.overridden);
  EXPECT_NE(check.error.find("不存在"), std::string::npos);
  EXPECT_NE(check.error.find(missing.string()), std::string::npos);
  EXPECT_TRUE(check.warning.empty());

  const std::filesystem::path directory = dir.path / "as-directory.img";
  std::filesystem::create_directories(directory);
  check = check_recipe_file(file, directory.string());
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.matched);
  EXPECT_NE(check.error.find("无法读取"), std::string::npos);
  EXPECT_TRUE(check.warning.empty());
}

TEST(AiRecipe, CheckRecipeFilesAppliesReplayOnlyPathOverrides) {
  ft::test::TempDir dir;
  const std::filesystem::path original = dir.path / "boot.img";
  const std::filesystem::path replacement = dir.path / "replacement.img";
  const std::filesystem::path matching_copy = dir.path / "copy.img";
  ft::test::write_text(original, "boot-image-data");
  ft::test::write_text(replacement, "different-content");
  ft::test::write_text(matching_copy, "boot-image-data");
  const Recipe recipe = valid_recipe(original, k40_snapshot());

  RecipePlaybackCheck check = check_recipe_files(recipe, {replacement.string()});
  EXPECT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.error.empty());
  EXPECT_TRUE(check.device_ok);
  EXPECT_TRUE(check.device_error.empty());
  ASSERT_EQ(check.files.size(), 1U);
  const RecipeFileCheck& overridden = check.files[0];
  EXPECT_EQ(overridden.recipe_path, original.string());
  EXPECT_EQ(overridden.path, replacement.string());
  EXPECT_TRUE(overridden.overridden);
  EXPECT_TRUE(overridden.ok);
  EXPECT_FALSE(overridden.matched);
  EXPECT_FALSE(overridden.warning.empty());
  EXPECT_TRUE(overridden.error.empty());
  EXPECT_NE(overridden.actual_sha256, overridden.expected_sha256);
  ASSERT_EQ(check.warnings.size(), 1U);
  EXPECT_NE(check.warnings[0].find(replacement.string()), std::string::npos);
  // Overrides never modify the recipe object.
  EXPECT_EQ(recipe.files[0].path, original.string());
  EXPECT_EQ(recipe.files[0].sha256, file_sha(original));

  check = check_recipe_files(recipe, {matching_copy.string()});
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.warnings.empty());
  EXPECT_EQ(check.files[0].path, matching_copy.string());
  EXPECT_TRUE(check.files[0].overridden);
  EXPECT_TRUE(check.files[0].matched);
  EXPECT_TRUE(check.files[0].warning.empty());

  check = check_recipe_files(recipe, {original.string()});
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.warnings.empty());
  EXPECT_FALSE(check.files[0].overridden);
  EXPECT_TRUE(check.files[0].matched);

  check = check_recipe_files(recipe, {""});
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_EQ(check.files[0].path, original.string());
  EXPECT_FALSE(check.files[0].overridden);
  EXPECT_TRUE(check.files[0].matched);

  check = check_recipe_files(recipe);
  ASSERT_TRUE(check.ok) << check.error;
  EXPECT_EQ(check.files[0].path, original.string());
  EXPECT_FALSE(check.files[0].overridden);

  const std::filesystem::path missing = dir.path / "gone.img";
  check = check_recipe_files(recipe, {missing.string()});
  EXPECT_FALSE(check.ok);
  EXPECT_NE(check.error.find("不存在"), std::string::npos);
  EXPECT_NE(check.error.find(missing.string()), std::string::npos);
  EXPECT_TRUE(check.files[0].overridden);
  EXPECT_FALSE(check.files[0].ok);
}

TEST(AiRecipe, CheckRecipeFilesReportsMissingFilesAsBlockingErrors) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const Recipe recipe = valid_recipe(image, k40_snapshot());
  const std::filesystem::path missing = dir.path / "extra-missing.img";
  Recipe with_missing = recipe;
  with_missing.files.push_back({missing.string(), std::string(64, 'a')});

  const RecipePlaybackCheck check = check_recipe_files(with_missing);
  EXPECT_FALSE(check.ok);
  EXPECT_TRUE(check.device_ok);
  EXPECT_NE(check.error.find("不存在"), std::string::npos);
  ASSERT_EQ(check.files.size(), 2U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_TRUE(check.files[0].matched);
  EXPECT_FALSE(check.files[1].ok);
  EXPECT_FALSE(check.files[1].matched);
  EXPECT_TRUE(check.files[1].warning.empty());
  EXPECT_TRUE(check.warnings.empty());
}

TEST(AiRecipe, PlaybackReportsSelectedPathOverridesAndWarnings) {
  ft::test::TempDir dir;
  const std::filesystem::path original = dir.path / "boot.img";
  const std::filesystem::path replacement = dir.path / "replacement.img";
  ft::test::write_text(original, "boot-image-data");
  ft::test::write_text(replacement, "different-content");
  DeviceSnapshot snapshot = k40_snapshot();
  const Recipe recipe = valid_recipe(original, snapshot);

  RecipePlaybackCheck check =
      check_recipe_playback(recipe, snapshot, true, {replacement.string()});
  EXPECT_TRUE(check.ok) << check.error;
  EXPECT_TRUE(check.error.empty());
  EXPECT_TRUE(check.device_ok);
  ASSERT_EQ(check.files.size(), 1U);
  EXPECT_TRUE(check.files[0].overridden);
  EXPECT_EQ(check.files[0].path, replacement.string());
  EXPECT_EQ(check.files[0].recipe_path, original.string());
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_FALSE(check.files[0].matched);
  EXPECT_FALSE(check.files[0].warning.empty());
  ASSERT_EQ(check.warnings.size(), 1U);
  EXPECT_EQ(recipe.files[0].path, original.string());

  snapshot.build = "OTHER-BUILD";
  check = check_recipe_playback(recipe, snapshot, true, {replacement.string()});
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("构建不匹配"), std::string::npos);
  EXPECT_NE(check.error.find("构建不匹配"), std::string::npos);
  ASSERT_EQ(check.warnings.size(), 1U);
  EXPECT_TRUE(check.files[0].ok);
  EXPECT_FALSE(check.files[0].matched);
}

TEST(AiRecipe, PlaybackRejectsInvalidRecipeBeforeCheckingFiles) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  DeviceSnapshot snapshot = k40_snapshot();
  Recipe recipe = valid_recipe(image, snapshot);
  recipe.version = 2;

  RecipePlaybackCheck check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_NE(check.error.find("不支持的配方版本"), std::string::npos);
  EXPECT_TRUE(check.device_ok);
  EXPECT_TRUE(check.files.empty());
  EXPECT_TRUE(check.warnings.empty());

  snapshot.build = "OTHER-BUILD";
  check = check_recipe_playback(recipe, snapshot);
  EXPECT_FALSE(check.ok);
  EXPECT_FALSE(check.device_ok);
  EXPECT_NE(check.device_error.find("构建不匹配"), std::string::npos);
  // Validation error wins over the device mismatch in the top-level error.
  EXPECT_NE(check.error.find("不支持的配方版本"), std::string::npos);
  EXPECT_TRUE(check.files.empty());

  const RecipePlaybackCheck files = check_recipe_files(recipe);
  EXPECT_FALSE(files.ok);
  EXPECT_NE(files.error.find("不支持的配方版本"), std::string::npos);
  EXPECT_TRUE(files.files.empty());
}

TEST(AiRecipe, StepModeRequirementsAndHighRiskHelpers) {
  RecipeStep backup;
  backup.tool = "liuguang_backup";
  backup.arguments = {{"partition", "boot"}};
  RecipeStep flash;
  flash.tool = "liuguang_flash";
  flash.arguments = {{"partition", "boot_a"}, {"image", "/tmp/boot.img"}};
  RecipeStep erase;
  erase.tool = "liuguang_erase";
  erase.arguments = {{"partition", "boot_a"}};
  RecipeStep reboot;
  reboot.tool = "liuguang_reboot";
  reboot.arguments = {{"target", "system"}};
  RecipeStep unknown;
  unknown.tool = "some_other_tool";

  EXPECT_EQ(recipe_step_mode_requirement(backup), RecipeStepModeRequirement::Fastboot);
  EXPECT_EQ(recipe_step_mode_requirement(flash), RecipeStepModeRequirement::Fastboot);
  EXPECT_EQ(recipe_step_mode_requirement(erase), RecipeStepModeRequirement::Fastboot);
  EXPECT_EQ(recipe_step_mode_requirement(reboot), RecipeStepModeRequirement::Any);
  EXPECT_EQ(recipe_step_mode_requirement(unknown), RecipeStepModeRequirement::Any);

  EXPECT_FALSE(recipe_step_is_high_risk(backup));
  EXPECT_TRUE(recipe_step_is_high_risk(flash));
  EXPECT_TRUE(recipe_step_is_high_risk(erase));
  EXPECT_FALSE(recipe_step_is_high_risk(reboot));
  EXPECT_FALSE(recipe_step_is_high_risk(unknown));

  Recipe recipe;
  EXPECT_FALSE(recipe_has_high_risk(recipe));
  recipe.steps = {backup, reboot};
  EXPECT_FALSE(recipe_has_high_risk(recipe));
  recipe.steps.push_back(flash);
  EXPECT_TRUE(recipe_has_high_risk(recipe));
  recipe.steps = {erase};
  EXPECT_TRUE(recipe_has_high_risk(recipe));
  recipe.steps = {backup, reboot, erase};
  EXPECT_TRUE(recipe_has_high_risk(recipe));
}

TEST(AiRecipe, ExportImportAndUnsafeIds) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  Recipe recipe = valid_recipe(image, k40_snapshot());
  recipe.id = "../../escape";
  ft::test::TempDir other;
  const RecipeOperationResult saved = save_recipe(test_paths(dir), recipe);
  EXPECT_FALSE(saved.ok);

  recipe.id.clear();
  const RecipeOperationResult saved_ok = save_recipe(test_paths(dir), recipe);
  ASSERT_TRUE(saved_ok.ok) << saved_ok.error;
  const std::filesystem::path export_path = other.path / "exported.json";
  const RecipeOperationResult exported =
      export_recipe_file(saved_ok.recipe, export_path);
  ASSERT_TRUE(exported.ok) << exported.error;

  const RecipeOperationResult imported =
      import_recipe_file(test_paths(other), export_path);
  ASSERT_TRUE(imported.ok) << imported.error;
  EXPECT_EQ(imported.recipe.steps.size(), 3U);
  EXPECT_TRUE(std::filesystem::exists(test_paths(other).recipes_dir() /
                                      (imported.recipe.id + ".json")));
}

TEST(AiRecipe, RecipeSummaryText) {
  ft::test::TempDir dir;
  const std::filesystem::path image = dir.path / "boot.img";
  ft::test::write_text(image, "boot-image-data");
  const Recipe recipe = valid_recipe(image, k40_snapshot());
  EXPECT_EQ(recipe_step_summary(recipe.steps[0]), "备份分区 boot");
  EXPECT_EQ(recipe_step_summary(recipe.steps[1]), "刷入镜像到 boot_a");
  EXPECT_EQ(recipe_step_summary(recipe.steps[2]), "重启设备到 系统");
  RecipeStep reboot;
  reboot.tool = "liuguang_reboot";
  reboot.arguments = {{"target", "recovery"}};
  EXPECT_EQ(recipe_step_summary(reboot), "重启设备到 Recovery");
  reboot.arguments = {{"target", "bootloader"}};
  EXPECT_EQ(recipe_step_summary(reboot), "重启设备到 Fastboot");
  reboot.arguments = {{"target", "fastbootd"}};
  EXPECT_EQ(recipe_step_summary(reboot), "重启设备到 FastbootD");
  EXPECT_NE(recipe_device_match_summary(recipe.device).find("型号 Redmi K40"),
            std::string::npos);
  EXPECT_EQ(recipe_device_match_summary({}), "未限制机型");
}

TEST(AiRecipe, RecordsSuccessfulActionsIncludingAllRebootTargets) {
  std::vector<RecipeStep> steps;
  std::vector<RecipeFile> files;
  const std::string image = "/tmp/boot.img";
  const std::string sha(64, 'a');
  const nlohmann::json flash = {{"partition", "boot_a"}, {"image", image}};

  EXPECT_TRUE(append_recipe_action(steps, files, "flash", flash, image, sha, "测试"));
  ASSERT_EQ(steps.size(), 1U);
  EXPECT_EQ(steps[0].tool, "liuguang_flash");
  EXPECT_EQ(steps[0].arguments.value("partition", ""), "boot_a");
  EXPECT_EQ(steps[0].note, "测试");
  ASSERT_EQ(files.size(), 1U);
  EXPECT_EQ(files[0].path, image);
  EXPECT_EQ(files[0].sha256, sha);

  EXPECT_TRUE(append_recipe_action(steps, files, "flash", flash, image, sha, ""));
  EXPECT_EQ(files.size(), 1U);
  EXPECT_FALSE(append_recipe_action(steps, files, "flash", flash, image, "", ""));
  EXPECT_FALSE(append_recipe_action(steps, files, "restore", flash, image, sha, ""));

  EXPECT_TRUE(append_recipe_action(steps, files, "backup", {{"partition", "boot"}},
                                   "", "", ""));
  EXPECT_TRUE(append_recipe_action(steps, files, "erase", {{"partition", "boot"}},
                                   "", "", ""));
  for (const char* target : {"system", "recovery", "bootloader", "fastbootd"}) {
    EXPECT_TRUE(append_recipe_action(steps, files, "reboot", {{"target", target}},
                                     "", "", ""));
  }
  ASSERT_EQ(steps.size(), 8U);
  EXPECT_EQ(steps[2].tool, "liuguang_backup");
  EXPECT_EQ(steps[3].tool, "liuguang_erase");
  EXPECT_EQ(steps[4].tool, "liuguang_reboot");
  EXPECT_EQ(steps[4].arguments.value("target", ""), "system");
  EXPECT_EQ(steps[5].arguments.value("target", ""), "recovery");
  EXPECT_EQ(steps[6].arguments.value("target", ""), "bootloader");
  EXPECT_EQ(steps[7].arguments.value("target", ""), "fastbootd");
}
