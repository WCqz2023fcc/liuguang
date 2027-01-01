#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "ai/ai_paths.h"
#include "ai/ai_prompt.h"

namespace ft::ai {

struct RecipeDeviceMatch {
  std::string model;
  std::string codename;
  std::string build;
};

struct RecipeFile {
  std::string path;
  std::string sha256;
};

struct RecipeStep {
  // Only the Liuguang action tools may appear here: liuguang_backup,
  // liuguang_flash, liuguang_erase and liuguang_reboot.
  std::string tool;
  nlohmann::json arguments = nlohmann::json::object();
  std::string note;
};

// Versioned, exportable flash recipe. JSON shape documented in
// docs/ai-assistant.md; `version` is currently 1.
struct Recipe {
  int version = 1;
  std::string id;
  std::string name;
  std::string note;
  RecipeDeviceMatch device;
  std::vector<RecipeFile> files;
  std::vector<RecipeStep> steps;
};

struct RecipeValidation {
  bool ok = true;
  std::string error;
};

struct RecipeLoadResult {
  bool ok = false;
  std::string error;
  Recipe recipe;
};

struct RecipeOperationResult {
  bool ok = false;
  std::string error;
  Recipe recipe;
};

struct RecipeFileCheck {
  // Path recorded in the recipe. Kept for display and for rewriting flash
  // step arguments when the user re-selected a local file.
  std::string recipe_path;
  // Effective path used for this check. Equals recipe_path unless the caller
  // re-selected a local file for replay.
  std::string path;
  std::string expected_sha256;
  std::string actual_sha256;
  std::uintmax_t size = 0;
  // True when the file is readable (content usable for playback). A SHA-256
  // mismatch does not clear ok; it is reported through matched/warning instead.
  bool ok = false;
  // True when the actual SHA-256 equals expected_sha256. Only meaningful when
  // the file was readable; always false when verification was skipped.
  bool matched = false;
  // True when the effective path differs from the recipe's recorded path.
  bool overridden = false;
  // Non-blocking warning, set when a readable file's SHA-256 differs from the
  // recipe record. Playback may continue with the current file.
  std::string warning;
  // Blocking error, set when the file is missing or unreadable.
  std::string error;
};

struct RecipePlaybackCheck {
  bool ok = true;
  std::string error;
  bool device_ok = true;
  std::string device_error;
  // Non-blocking warnings (for example file SHA-256 drift). Does not affect ok.
  std::vector<std::string> warnings;
  std::vector<RecipeFileCheck> files;
};

// Which device mode a recipe step requires before it can run.
enum class RecipeStepModeRequirement {
  Any,
  Adb,
  Fastboot,
};

[[nodiscard]] std::vector<std::string_view> recipe_tool_whitelist();
[[nodiscard]] bool is_recipe_tool_allowed(std::string_view tool);

[[nodiscard]] RecipeValidation validate_recipe(const Recipe& recipe);
[[nodiscard]] nlohmann::json recipe_to_json(const Recipe& recipe);
// Structural parse without validation. Used for fetched shared recipes whose
// local file paths are rebound before validate_recipe runs.
[[nodiscard]] RecipeLoadResult read_recipe_document(const nlohmann::json& document);
// The id is optional in input JSON. An unsafe id is discarded so it can never
// escape the recipes directory; save_recipe generates a fresh safe one.
[[nodiscard]] RecipeLoadResult recipe_from_json(const nlohmann::json& document);
[[nodiscard]] RecipeLoadResult parse_recipe_text(std::string_view text);

// Lists valid recipe files in `<data>/recipes`, sorted by name. Invalid files
// are skipped and reported through `error` when provided.
[[nodiscard]] std::vector<Recipe> load_recipes(const Paths& paths,
                                               std::string* error = nullptr);
[[nodiscard]] RecipeLoadResult load_recipe(const Paths& paths, std::string_view id);

// Validates and writes `<data>/recipes/<id>.json`. An empty id is generated;
// an existing recipe with the same id is replaced.
[[nodiscard]] RecipeOperationResult save_recipe(const Paths& paths, Recipe recipe);

// Writes a single recipe JSON document to a user-chosen destination.
[[nodiscard]] RecipeOperationResult export_recipe_file(
    const Recipe& recipe, const std::filesystem::path& destination);

// Reads an exported recipe, assigns a safe id when needed, validates and saves
// it into `<data>/recipes`.
[[nodiscard]] RecipeOperationResult import_recipe_file(
    const Paths& paths, const std::filesystem::path& source);

// Checks one recipe file. A readable file is ok even when its SHA-256 differs
// from the recipe record; the mismatch is reported as a non-blocking warning
// (ok=true, matched=false, warning set). Missing or unreadable files are
// blocking errors (ok=false, error set). When selected_path is non-empty it
// overrides the file's recorded path for this check only; the recipe is not
// modified.
[[nodiscard]] RecipeFileCheck check_recipe_file(const RecipeFile& file,
                                                const std::string& selected_path = {});

// Validates the recipe and checks every file without touching device criteria.
// selected_paths is parallel to recipe.files; an empty string or a short vector
// falls back to the recorded path. SHA-256 mismatches become non-blocking
// warnings; missing/unreadable files make ok false.
[[nodiscard]] RecipePlaybackCheck check_recipe_files(
    const Recipe& recipe, const std::vector<std::string>& selected_paths = {});

// Checks the recipe's device criteria against the current snapshot and verifies
// every recipe file's SHA-256. A recipe that is invalid never passes playback.
// SHA-256 mismatches are non-blocking warnings while missing/unreadable files
// remain blocking. selected_paths is parallel to recipe.files and only changes
// which local file is checked; the recipe object stays untouched.
[[nodiscard]] RecipePlaybackCheck check_recipe_playback(
    const Recipe& recipe, const DeviceSnapshot& current, bool verify_files = true,
    const std::vector<std::string>& selected_paths = {});

// backup/flash/erase require fastboot; reboot works in any mode.
[[nodiscard]] RecipeStepModeRequirement recipe_step_mode_requirement(const RecipeStep& step);
// flash/erase are the high-risk steps.
[[nodiscard]] bool recipe_step_is_high_risk(const RecipeStep& step);
[[nodiscard]] bool recipe_has_high_risk(const Recipe& recipe);

[[nodiscard]] std::string recipe_step_summary(const RecipeStep& step);
[[nodiscard]] std::string recipe_device_match_summary(const RecipeDeviceMatch& match);

// Appends one successful operation to a recipe draft. Used by the GUI service
// layer for both GUI and AI-triggered actions so recording stays off the UI
// layer. Returns false when the action is not a recipe step or its parameters
// are incomplete (for example a flash without an image SHA-256).
[[nodiscard]] bool append_recipe_action(std::vector<RecipeStep>& steps,
                                        std::vector<RecipeFile>& files,
                                        std::string_view action,
                                        const nlohmann::json& parameters,
                                        std::string_view file, std::string_view sha256,
                                        std::string_view note);

}  // namespace ft::ai
