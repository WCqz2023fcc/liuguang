#include "ai/ai_share.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <fstream>
#include <set>
#include <system_error>

#include "core/sha256.h"

namespace ft::ai {
namespace {

std::string trim_copy(std::string_view value) {
  const auto not_space = [](unsigned char character) {
    return std::isspace(character) == 0;
  };
  const auto begin = std::find_if(value.begin(), value.end(), not_space);
  if (begin == value.end()) {
    return {};
  }
  const auto end = std::find_if(value.rbegin(), value.rend(), not_space).base();
  return std::string(begin, end);
}

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

bool is_base64url_char(unsigned char character) {
  return std::isalnum(character) != 0 || character == '-' || character == '_';
}

std::string string_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_string()) {
    return {};
  }
  return found->get<std::string>();
}

bool has_nullable_string_field(const nlohmann::json& object, const char* key,
                               std::string* value, bool* present) {
  const auto found = object.find(key);
  if (found == object.end()) {
    return true;
  }
  if (found->is_null()) {
    value->clear();
    *present = false;
    return true;
  }
  if (!found->is_string()) {
    return false;
  }
  *value = found->get<std::string>();
  *present = !value->empty();
  return true;
}

std::optional<long long> integer_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || found->is_null()) {
    return std::nullopt;
  }
  if (found->is_number_unsigned()) {
    const unsigned long long value = found->get<unsigned long long>();
    if (value <= static_cast<unsigned long long>(LLONG_MAX)) {
      return static_cast<long long>(value);
    }
    return std::nullopt;
  }
  if (found->is_number_integer()) {
    return found->get<long long>();
  }
  return std::nullopt;
}

const nlohmann::json* object_field(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_object()) {
    return nullptr;
  }
  return &*found;
}

bool parse_object(std::string_view body, nlohmann::json* document, std::string* error,
                  const char* label) {
  try {
    *document = nlohmann::json::parse(body);
  } catch (const std::exception& exception) {
    *error = std::string(label) + "响应不是有效的 JSON：" + exception.what();
    return false;
  }
  if (!document->is_object()) {
    *error = std::string(label) + "响应必须是 JSON 对象";
    return false;
  }
  return true;
}

bool is_sha256_hex(std::string_view value) {
  return value.size() == 64 &&
         std::all_of(value.begin(), value.end(), [](unsigned char character) {
           return std::isxdigit(character) != 0;
         });
}

bool valid_code(std::string_view code, std::string_view prefix) {
  if (code.size() != kShareCodeLength || code.substr(0, prefix.size()) != prefix) {
    return false;
  }
  return std::all_of(code.begin() + static_cast<std::ptrdiff_t>(prefix.size()),
                     code.end(), [](unsigned char character) {
                       return is_base64url_char(character);
                     });
}

bool require_meta(const nlohmann::json& document, std::string_view code_key,
                  std::string* code, std::string* error, const char* label,
                  bool receipt) {
  *code = trim_copy(string_field(document, code_key.data()));
  const bool ok = receipt ? valid_receipt_code(*code) : valid_share_code(*code);
  if (!ok) {
    *error = std::string(label) + "响应缺少有效的 " + code_key.data();
    return false;
  }
  return true;
}

bool require_text(const nlohmann::json& document, const char* key, std::string* value,
                  std::string* error, const char* label) {
  *value = string_field(document, key);
  if (value->empty()) {
    *error = std::string(label) + "响应缺少 " + key;
    return false;
  }
  return true;
}

}  // namespace

bool valid_share_code(std::string_view code) {
  return valid_code(trim_copy(code), "rc_");
}

bool valid_receipt_code(std::string_view code) {
  return valid_code(trim_copy(code), "dg_");
}

ShareBodyResult build_recipe_share_body(const Recipe& recipe) {
  ShareBodyResult result;
  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.error = validation.error;
    return result;
  }
  result.body = recipe_to_json(recipe).dump();
  if (result.body.size() > kMaxRecipeShareBytes) {
    result.error = "配方内容超过 256 KiB 分享上限（当前 " +
                   std::to_string(result.body.size()) + " 字节）";
    result.body.clear();
    return result;
  }
  result.ok = true;
  return result;
}

RecipeShareUpload parse_recipe_share_upload(std::string_view body) {
  RecipeShareUpload result;
  nlohmann::json document;
  if (!parse_object(body, &document, &result.error, "配方分享")) {
    return result;
  }
  if (!require_meta(document, "share_code", &result.share_code, &result.error,
                    "配方分享", false)) {
    return result;
  }
  if (!require_text(document, "name", &result.name, &result.error, "配方分享")) {
    return result;
  }
  if (!require_text(document, "created_at", &result.created_at, &result.error,
                    "配方分享") ||
      !require_text(document, "expires_at", &result.expires_at, &result.error,
                    "配方分享")) {
    return result;
  }
  if (!has_nullable_string_field(document, "recipe_id", &result.recipe_id,
                                 &result.has_recipe_id)) {
    result.error = "配方分享响应的 recipe_id 必须是字符串或 null";
    return result;
  }
  const std::optional<long long> size_bytes = integer_field(document, "size_bytes");
  if (!size_bytes.has_value() || *size_bytes < 0) {
    result.error = "配方分享响应缺少有效的 size_bytes";
    return result;
  }
  result.size_bytes = *size_bytes;
  result.ok = true;
  return result;
}

RecipeShareList parse_recipe_share_list(std::string_view body) {
  RecipeShareList result;
  nlohmann::json document;
  if (!parse_object(body, &document, &result.error, "配方分享列表")) {
    return result;
  }
  const auto items = document.find("items");
  if (items == document.end() || !items->is_array()) {
    result.error = "配方分享列表响应缺少 items 数组";
    return result;
  }
  result.limit = integer_field(document, "limit").value_or(100);
  result.max_upload_bytes =
      integer_field(document, "max_upload_bytes").value_or(
          static_cast<long long>(kMaxRecipeShareBytes));
  for (const nlohmann::json& entry : *items) {
    if (!entry.is_object()) {
      result.error = "配方分享列表的 items 元素必须是对象";
      result.items.clear();
      result.ok = false;
      return result;
    }
    RecipeShareItem item;
    if (!require_meta(entry, "share_code", &item.share_code, &result.error,
                      "配方分享列表", false)) {
      result.items.clear();
      return result;
    }
    item.name = string_field(entry, "name");
    if (item.name.empty()) {
      result.error = "配方分享列表项缺少 name";
      result.items.clear();
      return result;
    }
    bool has_recipe_id = false;
    if (!has_nullable_string_field(entry, "recipe_id", &item.recipe_id,
                                   &has_recipe_id)) {
      result.error = "配方分享列表项的 recipe_id 必须是字符串或 null";
      result.items.clear();
      return result;
    }
    item.created_at = string_field(entry, "created_at");
    item.expires_at = string_field(entry, "expires_at");
    item.last_fetched_at = string_field(entry, "last_fetched_at");
    item.size_bytes = integer_field(entry, "size_bytes").value_or(0);
    item.fetch_count = integer_field(entry, "fetch_count").value_or(0);
    result.items.push_back(std::move(item));
  }
  result.ok = true;
  return result;
}

FetchedRecipeShare parse_fetched_recipe_share(std::string_view body) {
  FetchedRecipeShare result;
  nlohmann::json document;
  if (!parse_object(body, &document, &result.error, "共享配方")) {
    return result;
  }
  if (!require_meta(document, "share_code", &result.share_code, &result.error,
                    "共享配方", false)) {
    return result;
  }
  if (!require_text(document, "name", &result.name, &result.error, "共享配方") ||
      !require_text(document, "created_at", &result.created_at, &result.error,
                    "共享配方") ||
      !require_text(document, "expires_at", &result.expires_at, &result.error,
                    "共享配方")) {
    return result;
  }
  bool has_recipe_id = false;
  if (!has_nullable_string_field(document, "recipe_id", &result.recipe_id,
                                 &has_recipe_id)) {
    result.error = "共享配方响应的 recipe_id 必须是字符串或 null";
    return result;
  }
  result.size_bytes = integer_field(document, "size_bytes").value_or(0);
  const nlohmann::json* recipe = object_field(document, "recipe");
  if (recipe == nullptr) {
    result.error = "共享配方响应缺少 recipe 对象";
    return result;
  }
  result.recipe = *recipe;
  result.ok = true;
  return result;
}

RecipeShareDelete parse_recipe_share_delete(std::string_view body) {
  RecipeShareDelete result;
  nlohmann::json document;
  if (!parse_object(body, &document, &result.error, "删除配方分享")) {
    return result;
  }
  const auto deleted = document.find("deleted");
  if (deleted == document.end() || !deleted->is_boolean() || !deleted->get<bool>()) {
    result.error = "删除配方分享响应缺少 deleted=true";
    return result;
  }
  result.deleted = true;
  if (!require_meta(document, "share_code", &result.share_code, &result.error,
                    "删除配方分享", false) ||
      !require_text(document, "deleted_at", &result.deleted_at, &result.error,
                    "删除配方分享")) {
    return result;
  }
  result.ok = true;
  return result;
}

DiagnosticShareUpload parse_diagnostic_share_upload(std::string_view body) {
  DiagnosticShareUpload result;
  nlohmann::json document;
  if (!parse_object(body, &document, &result.error, "诊断包上传")) {
    return result;
  }
  if (!require_meta(document, "receipt_code", &result.receipt_code, &result.error,
                    "诊断包上传", true)) {
    return result;
  }
  const std::optional<long long> size_bytes = integer_field(document, "size_bytes");
  if (!size_bytes.has_value() || *size_bytes < 0) {
    result.error = "诊断包上传响应缺少有效的 size_bytes";
    return result;
  }
  result.size_bytes = *size_bytes;
  result.sha256 = lower_ascii(string_field(document, "sha256"));
  if (!is_sha256_hex(result.sha256)) {
    result.error = "诊断包上传响应缺少有效的 sha256";
    return result;
  }
  if (!require_text(document, "created_at", &result.created_at, &result.error,
                    "诊断包上传") ||
      !require_text(document, "expires_at", &result.expires_at, &result.error,
                    "诊断包上传")) {
    return result;
  }
  result.ok = true;
  return result;
}

DiagnosticUploadBody read_diagnostic_upload(const std::filesystem::path& zip_path) {
  DiagnosticUploadBody result;
  std::error_code ec;
  if (zip_path.empty() || !std::filesystem::is_regular_file(zip_path, ec)) {
    result.error = "找不到诊断包文件：" + zip_path.string();
    return result;
  }
  const std::uintmax_t size = std::filesystem::file_size(zip_path, ec);
  if (ec) {
    result.error = "无法读取诊断包大小：" + zip_path.string();
    return result;
  }
  if (size > kMaxDiagnosticShareBytes) {
    result.error = "诊断包超过 5 MiB 上传上限（当前 " +
                   std::to_string(size / 1024) + " KiB）";
    return result;
  }
  std::ifstream stream(zip_path, std::ios::binary);
  if (!stream) {
    result.error = "无法打开诊断包：" + zip_path.string();
    return result;
  }
  result.data.assign((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
  if (result.data.empty()) {
    result.error = "诊断包内容为空，无法上传";
    result.data.clear();
    return result;
  }
  if (result.data.size() < 4 || result.data[0] != 'P' || result.data[1] != 'K' ||
      result.data[2] != '\x03' || result.data[3] != '\x04') {
    result.error = "诊断包不是有效的 ZIP 文件（缺少 PK\\x03\\x04 文件头）";
    result.data.clear();
    return result;
  }
  result.sha256 = core::sha256_hex(result.data);
  result.ok = true;
  return result;
}

RecipeLoadResult read_shared_recipe(std::string_view recipe_json) {
  RecipeLoadResult result;
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(recipe_json);
  } catch (const std::exception& exception) {
    result.error = "共享配方不是有效的 JSON：" + std::string(exception.what());
    return result;
  }
  RecipeLoadResult parsed = read_recipe_document(document);
  if (!parsed.ok) {
    result.error = parsed.error;
    return result;
  }
  result.ok = true;
  result.recipe = std::move(parsed.recipe);
  return result;
}

SharedRecipeBindResult bind_shared_recipe_files(
    const nlohmann::json& recipe_document,
    const std::map<std::string, std::string>& local_paths_by_sha256) {
  SharedRecipeBindResult result;
  RecipeLoadResult parsed = read_recipe_document(recipe_document);
  if (!parsed.ok) {
    result.error = parsed.error;
    return result;
  }
  Recipe recipe = std::move(parsed.recipe);

  std::map<std::string, std::string> old_to_new;
  std::set<std::string> new_paths;
  for (RecipeFile& file : recipe.files) {
    const std::string sha = lower_ascii(trim_copy(file.sha256));
    if (!is_sha256_hex(sha)) {
      result.error = "共享配方的文件缺少有效的 SHA-256：" + file.path;
      return result;
    }
    const auto binding = local_paths_by_sha256.find(sha);
    if (binding == local_paths_by_sha256.end() || binding->second.empty()) {
      result.error = "尚未为本机文件选择匹配的文件（SHA-256 " + sha + "）";
      return result;
    }
    const std::filesystem::path local(binding->second);
    if (!local.is_absolute()) {
      result.error = "本机文件必须是绝对路径：" + binding->second;
      return result;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(local, ec)) {
      result.error = "本机文件不存在：" + binding->second;
      return result;
    }
    const auto fingerprint = core::fingerprint_file(local);
    if (!fingerprint.ok()) {
      result.error = "无法读取本机文件：" + binding->second;
      return result;
    }
    if (lower_ascii(fingerprint.value().sha256) != sha) {
      result.error = "所选本机文件的 SHA-256 与配方不一致：" + binding->second;
      return result;
    }
    const std::string normalized_new =
        std::filesystem::path(binding->second).lexically_normal().string();
    if (!new_paths.insert(normalized_new).second) {
      result.error = "多个配方文件指向同一个本机文件：" + binding->second;
      return result;
    }
    old_to_new[std::filesystem::path(file.path).lexically_normal().string()] =
        normalized_new;
    file.path = binding->second;
    file.sha256 = sha;
  }

  for (std::size_t index = 0; index < recipe.steps.size(); ++index) {
    RecipeStep& step = recipe.steps[index];
    if (step.tool != "liuguang_flash") {
      continue;
    }
    const auto image = step.arguments.find("image");
    if (image == step.arguments.end() || !image->is_string()) {
      result.error = "第 " + std::to_string(index + 1) + " 步缺少镜像路径";
      return result;
    }
    const std::string old_path = image->get<std::string>();
    const auto mapped =
        old_to_new.find(std::filesystem::path(old_path).lexically_normal().string());
    if (mapped == old_to_new.end()) {
      result.error = "第 " + std::to_string(index + 1) + " 步引用的镜像不在配方 files 中：" +
                     old_path;
      return result;
    }
    *image = mapped->second;
  }

  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.error = validation.error;
    return result;
  }
  recipe.id.clear();
  result.ok = true;
  result.recipe = std::move(recipe);
  return result;
}

}  // namespace ft::ai
