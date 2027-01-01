#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "ai/ai_recipe.h"

namespace ft::ai {

// Cloud sharing limits from the server contract (defaults; the server may
// advertise different values in its responses).
inline constexpr std::size_t kMaxRecipeShareBytes = 256 * 1024;
inline constexpr std::size_t kMaxDiagnosticShareBytes = 5 * 1024 * 1024;
// rc_/dg_ followed by 22 base64url characters.
inline constexpr std::size_t kShareCodeLength = 25;
inline constexpr std::size_t kReceiptCodeLength = 25;

[[nodiscard]] bool valid_share_code(std::string_view code);
[[nodiscard]] bool valid_receipt_code(std::string_view code);

// Builds the JSON body for POST /api/recipes from a locally validated recipe.
// The server stores that document unchanged, including local file paths.
struct ShareBodyResult {
  bool ok = false;
  std::string error;
  std::string body;
};
[[nodiscard]] ShareBodyResult build_recipe_share_body(const Recipe& recipe);

struct RecipeShareUpload {
  bool ok = false;
  std::string error;
  std::string share_code;
  std::string name;
  std::string recipe_id;
  bool has_recipe_id = false;
  std::string created_at;
  std::string expires_at;
  long long size_bytes = 0;
};
[[nodiscard]] RecipeShareUpload parse_recipe_share_upload(std::string_view body);

struct RecipeShareItem {
  std::string share_code;
  std::string name;
  std::string recipe_id;
  std::string created_at;
  std::string expires_at;
  std::string last_fetched_at;
  long long size_bytes = 0;
  long long fetch_count = 0;
};

struct RecipeShareList {
  bool ok = false;
  std::string error;
  std::vector<RecipeShareItem> items;
  long long limit = 0;
  long long max_upload_bytes = 0;
};
[[nodiscard]] RecipeShareList parse_recipe_share_list(std::string_view body);

struct FetchedRecipeShare {
  bool ok = false;
  std::string error;
  std::string share_code;
  std::string name;
  std::string recipe_id;
  std::string created_at;
  std::string expires_at;
  long long size_bytes = 0;
  nlohmann::json recipe = nlohmann::json::object();
};
[[nodiscard]] FetchedRecipeShare parse_fetched_recipe_share(std::string_view body);

struct RecipeShareDelete {
  bool ok = false;
  std::string error;
  bool deleted = false;
  std::string share_code;
  std::string deleted_at;
};
[[nodiscard]] RecipeShareDelete parse_recipe_share_delete(std::string_view body);

struct DiagnosticShareUpload {
  bool ok = false;
  std::string error;
  std::string receipt_code;
  long long size_bytes = 0;
  std::string sha256;
  std::string created_at;
  std::string expires_at;
};
[[nodiscard]] DiagnosticShareUpload parse_diagnostic_share_upload(std::string_view body);

// Reads a diagnostics ZIP for upload and checks the client-side size and ZIP
// signature gates before any network request is made.
struct DiagnosticUploadBody {
  bool ok = false;
  std::string error;
  std::string data;
  std::string sha256;
};
[[nodiscard]] DiagnosticUploadBody read_diagnostic_upload(
    const std::filesystem::path& zip_path);

// Parses a shared recipe document without requiring files on this machine.
[[nodiscard]] RecipeLoadResult read_shared_recipe(std::string_view recipe_json);

// Rebinds every file of a shared recipe to a local file matched by SHA-256,
// rewrites liuguang_flash image arguments, then validates the result. The
// returned recipe has no id so saving always creates a fresh local copy.
struct SharedRecipeBindResult {
  bool ok = false;
  std::string error;
  Recipe recipe;
};
[[nodiscard]] SharedRecipeBindResult bind_shared_recipe_files(
    const nlohmann::json& recipe_document,
    const std::map<std::string, std::string>& local_paths_by_sha256);

}  // namespace ft::ai
