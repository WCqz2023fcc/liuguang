#include "ai/ai_recipe.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <system_error>

#include "ai/ai_util.h"
#include "core/sha256.h"
#include "platform/host.h"

namespace ft::ai {
namespace {

std::string read_text_file(const std::filesystem::path& path, bool* ok,
                           std::string* error) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    if (std::filesystem::exists(path)) {
      *ok = false;
      *error = "无法读取 " + path.string();
    }
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

bool write_text_file(const std::filesystem::path& path, std::string_view content,
                     std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    *error = "无法创建目录 " + path.parent_path().string() + "：" + ec.message();
    return false;
  }
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream) {
    *error = "无法写入 " + path.string();
    return false;
  }
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
  if (!stream) {
    *error = "写入失败 " + path.string();
    return false;
  }
  return true;
}

std::string string_or_empty(const nlohmann::json& object, const char* key) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_string()) {
    return {};
  }
  return found->get<std::string>();
}

std::string trim_copy(std::string value) {
  const auto is_space = [](unsigned char character) {
    return std::isspace(character) != 0;
  };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(),
                                          [&](unsigned char c) { return !is_space(c); }));
  value.erase(std::find_if(value.rbegin(), value.rend(),
                           [&](unsigned char c) { return !is_space(c); })
                  .base(),
              value.end());
  return value;
}

bool has_control_char(std::string_view value) {
  return std::any_of(value.begin(), value.end(), [](unsigned char character) {
    return character < 0x20 && character != '\n' && character != '\r' &&
           character != '\t';
  });
}

bool is_safe_recipe_id(std::string_view id) {
  if (id.empty() || id == "." || id == ".." || id.size() > 128) {
    return false;
  }
  return std::all_of(id.begin(), id.end(), [](unsigned char character) {
    return std::isalnum(character) != 0 || character == '-' || character == '_' ||
           character == '.';
  });
}

std::string make_recipe_id() {
  std::random_device device;
  const std::uint64_t random =
      (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device());
  return "recipe-" + compact_utc_timestamp() + "-" + std::to_string(random);
}

bool is_sha256(std::string_view value) {
  return value.size() == 64 && std::all_of(value.begin(), value.end(), [](unsigned char c) {
           return std::isxdigit(c) != 0;
         });
}

std::string lower_ascii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

bool is_absolute_path(const std::string& value) {
  if (value.empty() || value.find('\0') != std::string::npos) {
    return false;
  }
  return std::filesystem::path(value).is_absolute();
}

std::string normalized_path(const std::string& value) {
  return std::filesystem::path(value).lexically_normal().string();
}

bool valid_partition(std::string_view value) {
  if (value.empty() || value.size() > 128 || value.front() == '-') {
    return false;
  }
  return std::none_of(value.begin(), value.end(), [](char character) {
    return std::isspace(static_cast<unsigned char>(character)) != 0 ||
           character == '/' || character == '\\';
  });
}

bool valid_reboot_target(std::string_view value) {
  return value == "system" || value == "recovery" || value == "bootloader" ||
         value == "fastbootd";
}

RecipeValidation fail(std::string message) {
  RecipeValidation result;
  result.ok = false;
  result.error = std::move(message);
  return result;
}

RecipeValidation validate_step_keys(const nlohmann::json& arguments,
                                    std::initializer_list<const char*> allowed,
                                    const std::string& tool) {
  for (auto iterator = arguments.begin(); iterator != arguments.end(); ++iterator) {
    bool known = false;
    for (const char* key : allowed) {
      if (iterator.key() == key) {
        known = true;
        break;
      }
    }
    if (!known) {
      return fail(tool + " 步骤包含不允许的参数：" + iterator.key());
    }
  }
  return {};
}

std::string join_problems(const std::vector<std::string>& problems) {
  std::string joined;
  for (const std::string& problem : problems) {
    if (!joined.empty()) {
      joined += "；";
    }
    joined += problem;
  }
  return joined;
}

std::vector<std::string> device_match_problems(const Recipe& recipe,
                                               const DeviceSnapshot& current) {
  std::vector<std::string> problems;
  if (!current.connected) {
    problems.push_back("当前没有已选设备");
    return problems;
  }
  bool unknown = false;
  const auto check_field = [&](const std::string& label, const std::string& expected,
                               const std::string& actual) {
    if (expected.empty()) {
      return;
    }
    if (actual.empty()) {
      unknown = true;
      return;
    }
    if (actual != expected) {
      problems.push_back(label + "不匹配：当前 " + actual + "，配方要求 " + expected);
    }
  };
  check_field("机型", recipe.device.model, current.model);
  check_field("代号", recipe.device.codename, current.codename);
  check_field("构建", recipe.device.build, current.build);
  if (unknown) {
    problems.push_back("未知，无法确认机型匹配，请先识别设备");
  }
  return problems;
}

RecipeFileCheck make_file_check(const RecipeFile& file, const std::string& selected_path,
                                bool verify) {
  RecipeFileCheck check;
  check.recipe_path = file.path;
  check.path = selected_path.empty() ? file.path : selected_path;
  check.expected_sha256 = file.sha256;
  check.overridden = check.path != check.recipe_path;
  if (!verify) {
    // Device-only pre-flight: no file content is re-read and nothing blocks.
    check.ok = true;
    return check;
  }

  const core::Result<core::FileFingerprint> fingerprint =
      core::fingerprint_file(platform::path_from_utf8(check.path));
  if (!fingerprint.ok()) {
    std::error_code ec;
    const bool exists =
        std::filesystem::exists(platform::path_from_utf8(check.path), ec);
    if (exists) {
      check.error = "无法读取文件：" + check.path + "（" + fingerprint.error().message + "）";
    } else {
      check.error = "文件不存在：" + check.path;
    }
    check.ok = false;
    return check;
  }

  check.size = fingerprint.value().size;
  check.actual_sha256 = fingerprint.value().sha256;
  check.matched = lower_ascii(check.actual_sha256) == lower_ascii(file.sha256);
  // A readable file never blocks playback; SHA-256 drift is a warning only.
  check.ok = true;
  if (!check.matched) {
    check.warning = "SHA-256 不一致：文件内容与配方记录不同，继续回放将使用当前文件";
  }
  return check;
}

RecipePlaybackCheck check_recipe_files_unchecked(
    const Recipe& recipe, const std::vector<std::string>& selected_paths,
    bool verify_files, std::vector<std::string>* problems) {
  RecipePlaybackCheck result;
  for (std::size_t index = 0; index < recipe.files.size(); ++index) {
    const std::string selected =
        index < selected_paths.size() ? selected_paths[index] : std::string();
    RecipeFileCheck check =
        make_file_check(recipe.files[index], selected, verify_files);
    if (verify_files) {
      if (!check.ok) {
        problems->push_back(check.error);
      } else if (!check.warning.empty()) {
        result.warnings.push_back("文件 SHA-256 不一致：" + check.path +
                                  "（继续回放将使用当前文件）");
      }
    }
    result.files.push_back(std::move(check));
  }
  return result;
}

}  // namespace

std::vector<std::string_view> recipe_tool_whitelist() {
  return {"liuguang_backup", "liuguang_flash", "liuguang_erase",
          "liuguang_reboot"};
}

bool is_recipe_tool_allowed(std::string_view tool) {
  for (const std::string_view allowed : recipe_tool_whitelist()) {
    if (allowed == tool) {
      return true;
    }
  }
  return false;
}

RecipeValidation validate_recipe(const Recipe& recipe) {
  if (recipe.version != 1) {
    return fail("不支持的配方版本：" + std::to_string(recipe.version));
  }
  if (trim_copy(recipe.name).empty()) {
    return fail("配方名称不能为空");
  }
  if (recipe.name.find('\n') != std::string::npos ||
      recipe.name.find('\r') != std::string::npos) {
    return fail("配方名称不能包含换行");
  }
  if (!recipe.id.empty() && !is_safe_recipe_id(recipe.id)) {
    return fail("配方 id 只能包含字母、数字、点、下划线和连字符");
  }
  if (recipe.steps.empty()) {
    return fail("配方至少需要一个步骤");
  }
  if (has_control_char(recipe.device.model) || has_control_char(recipe.device.codename) ||
      has_control_char(recipe.device.build)) {
    return fail("机型匹配条件包含控制字符");
  }

  std::set<std::string> file_paths;
  for (const RecipeFile& file : recipe.files) {
    if (!is_absolute_path(file.path)) {
      return fail("配方文件必须是绝对路径：" + file.path);
    }
    if (!is_sha256(file.sha256)) {
      return fail("配方文件缺少有效的 SHA-256：" + file.path);
    }
    const std::string key = normalized_path(file.path);
    if (!file_paths.insert(key).second) {
      return fail("配方文件重复：" + file.path);
    }
  }

  for (std::size_t index = 0; index < recipe.steps.size(); ++index) {
    const RecipeStep& step = recipe.steps[index];
    const std::string prefix = "第 " + std::to_string(index + 1) + " 步";
    if (!is_recipe_tool_allowed(step.tool)) {
      return fail(prefix + "使用了不在白名单中的工具：" + step.tool);
    }
    if (!step.arguments.is_object()) {
      return fail(prefix + "的参数必须是 JSON 对象");
    }
    if (step.tool == "liuguang_backup") {
      if (auto checked = validate_step_keys(step.arguments, {"partition"}, step.tool);
          !checked.ok) {
        return fail(prefix + "：" + checked.error);
      }
      const auto partition = step.arguments.find("partition");
      if (partition == step.arguments.end() || !partition->is_string() ||
          !valid_partition(partition->get<std::string>())) {
        return fail(prefix + "的分区名无效");
      }
    } else if (step.tool == "liuguang_erase") {
      if (auto checked = validate_step_keys(step.arguments, {"partition"}, step.tool);
          !checked.ok) {
        return fail(prefix + "：" + checked.error);
      }
      const auto partition = step.arguments.find("partition");
      if (partition == step.arguments.end() || !partition->is_string() ||
          !valid_partition(partition->get<std::string>())) {
        return fail(prefix + "的分区名无效");
      }
    } else if (step.tool == "liuguang_flash") {
      if (auto checked = validate_step_keys(step.arguments, {"partition", "image"},
                                            step.tool);
          !checked.ok) {
        return fail(prefix + "：" + checked.error);
      }
      const auto partition = step.arguments.find("partition");
      const auto image = step.arguments.find("image");
      if (partition == step.arguments.end() || !partition->is_string() ||
          !valid_partition(partition->get<std::string>())) {
        return fail(prefix + "的分区名无效");
      }
      if (image == step.arguments.end() || !image->is_string()) {
        return fail(prefix + "缺少镜像路径");
      }
      const std::string image_path = image->get<std::string>();
      if (!is_absolute_path(image_path)) {
        return fail(prefix + "的镜像路径必须是绝对路径");
      }
      if (file_paths.count(normalized_path(image_path)) == 0) {
        return fail(prefix + "的镜像文件未在 files 中提供 SHA-256：" + image_path);
      }
    } else if (step.tool == "liuguang_reboot") {
      if (auto checked = validate_step_keys(step.arguments, {"target"}, step.tool);
          !checked.ok) {
        return fail(prefix + "：" + checked.error);
      }
      const auto target = step.arguments.find("target");
      if (target == step.arguments.end() || !target->is_string() ||
          !valid_reboot_target(target->get<std::string>())) {
        return fail(prefix + "的重启目标无效");
      }
    }
  }
  return {};
}

nlohmann::json recipe_to_json(const Recipe& recipe) {
  nlohmann::json document = nlohmann::json::object();
  document["version"] = recipe.version;
  if (!recipe.id.empty()) {
    document["id"] = recipe.id;
  }
  document["name"] = recipe.name;
  document["note"] = recipe.note;
  document["device"] = {{"model", recipe.device.model},
                        {"codename", recipe.device.codename},
                        {"build", recipe.device.build}};
  document["files"] = nlohmann::json::array();
  for (const RecipeFile& file : recipe.files) {
    document["files"].push_back({{"path", file.path}, {"sha256", file.sha256}});
  }
  document["steps"] = nlohmann::json::array();
  for (const RecipeStep& step : recipe.steps) {
    document["steps"].push_back({{"tool", step.tool},
                                 {"arguments", step.arguments},
                                 {"note", step.note}});
  }
  return document;
}

RecipeLoadResult read_recipe_document(const nlohmann::json& document) {
  RecipeLoadResult result;
  if (!document.is_object()) {
    result.error = "配方必须是一个 JSON 对象";
    return result;
  }
  const auto version = document.find("version");
  if (version == document.end() || !version->is_number_integer()) {
    result.error = "配方缺少整数 version";
    return result;
  }
  Recipe recipe;
  recipe.version = version->get<int>();
  const std::string id = string_or_empty(document, "id");
  if (is_safe_recipe_id(id)) {
    recipe.id = id;
  }
  recipe.name = string_or_empty(document, "name");
  recipe.note = string_or_empty(document, "note");

  const auto device = document.find("device");
  if (device != document.end() && device->is_object()) {
    recipe.device.model = string_or_empty(*device, "model");
    recipe.device.codename = string_or_empty(*device, "codename");
    recipe.device.build = string_or_empty(*device, "build");
  } else if (device != document.end()) {
    result.error = "配方 device 必须是对象";
    return result;
  }

  const auto files = document.find("files");
  if (files != document.end()) {
    if (!files->is_array()) {
      result.error = "配方 files 必须是数组";
      return result;
    }
    for (const nlohmann::json& entry : *files) {
      if (!entry.is_object()) {
        result.error = "配方 files 的元素必须是对象";
        return result;
      }
      RecipeFile file;
      file.path = string_or_empty(entry, "path");
      file.sha256 = lower_ascii(string_or_empty(entry, "sha256"));
      recipe.files.push_back(std::move(file));
    }
  }

  const auto steps = document.find("steps");
  if (steps == document.end() || !steps->is_array()) {
    result.error = "配方缺少 steps 数组";
    return result;
  }
  for (const nlohmann::json& entry : *steps) {
    if (!entry.is_object()) {
      result.error = "配方 steps 的元素必须是对象";
      return result;
    }
    RecipeStep step;
    step.tool = string_or_empty(entry, "tool");
    const auto arguments = entry.find("arguments");
    if (arguments != entry.end()) {
      if (!arguments->is_object()) {
        result.error = "配方步骤 arguments 必须是对象";
        return result;
      }
      step.arguments = *arguments;
    }
    step.note = string_or_empty(entry, "note");
    recipe.steps.push_back(std::move(step));
  }

  result.ok = true;
  result.recipe = std::move(recipe);
  return result;
}

RecipeLoadResult recipe_from_json(const nlohmann::json& document) {
  RecipeLoadResult result = read_recipe_document(document);
  if (!result.ok) {
    return result;
  }
  const RecipeValidation validation = validate_recipe(result.recipe);
  if (!validation.ok) {
    result.ok = false;
    result.error = validation.error;
    result.recipe = {};
    return result;
  }
  return result;
}

RecipeLoadResult parse_recipe_text(std::string_view text) {
  RecipeLoadResult result;
  try {
    return recipe_from_json(nlohmann::json::parse(text));
  } catch (const std::exception& exception) {
    result.error = "配方不是有效的 JSON：" + std::string(exception.what());
    return result;
  }
}

std::vector<Recipe> load_recipes(const Paths& paths, std::string* error) {
  std::vector<Recipe> recipes;
  std::error_code ec;
  if (!std::filesystem::is_directory(paths.recipes_dir(), ec)) {
    return recipes;
  }
  for (const auto& entry : std::filesystem::directory_iterator(
           paths.recipes_dir(), std::filesystem::directory_options::skip_permission_denied,
           ec)) {
    if (ec) {
      break;
    }
    if (!entry.is_regular_file() || entry.path().extension() != ".json") {
      continue;
    }
    bool read_ok = true;
    std::string read_error;
    const std::string content = read_text_file(entry.path(), &read_ok, &read_error);
    if (!read_ok) {
      if (error != nullptr) {
        *error = read_error;
      }
      continue;
    }
    RecipeLoadResult loaded = parse_recipe_text(content);
    if (!loaded.ok) {
      if (error != nullptr) {
        *error = "跳过配方 " + entry.path().filename().string() + "：" + loaded.error;
      }
      continue;
    }
    if (loaded.recipe.id.empty()) {
      loaded.recipe.id = entry.path().stem().string();
    }
    recipes.push_back(std::move(loaded.recipe));
  }
  std::sort(recipes.begin(), recipes.end(), [](const Recipe& left, const Recipe& right) {
    return left.name < right.name;
  });
  return recipes;
}

RecipeLoadResult load_recipe(const Paths& paths, std::string_view id) {
  RecipeLoadResult result;
  if (!is_safe_recipe_id(id)) {
    result.error = "配方 id 无效";
    return result;
  }
  const std::filesystem::path path = paths.recipes_dir() / (std::string(id) + ".json");
  bool read_ok = true;
  std::string read_error;
  const std::string content = read_text_file(path, &read_ok, &read_error);
  if (!read_ok) {
    result.error = read_error;
    return result;
  }
  if (content.empty()) {
    result.error = "配方不存在：" + std::string(id);
    return result;
  }
  result = parse_recipe_text(content);
  if (result.ok && result.recipe.id.empty()) {
    result.recipe.id = std::string(id);
  }
  return result;
}

RecipeOperationResult save_recipe(const Paths& paths, Recipe recipe) {
  RecipeOperationResult result;
  if (recipe.id.empty()) {
    recipe.id = make_recipe_id();
  }
  if (!is_safe_recipe_id(recipe.id)) {
    result.error = "配方 id 只能包含字母、数字、点、下划线和连字符";
    return result;
  }
  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.error = validation.error;
    return result;
  }
  const std::filesystem::path path = paths.recipes_dir() / (recipe.id + ".json");
  if (!write_text_file(path, recipe_to_json(recipe).dump(2) + "\n", &result.error)) {
    return result;
  }
  result.ok = true;
  result.recipe = std::move(recipe);
  return result;
}

RecipeOperationResult export_recipe_file(const Recipe& recipe,
                                         const std::filesystem::path& destination) {
  RecipeOperationResult result;
  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.error = validation.error;
    return result;
  }
  if (!write_text_file(destination, recipe_to_json(recipe).dump(2) + "\n",
                       &result.error)) {
    return result;
  }
  result.ok = true;
  result.recipe = recipe;
  return result;
}

RecipeOperationResult import_recipe_file(const Paths& paths,
                                         const std::filesystem::path& source) {
  RecipeOperationResult result;
  bool read_ok = true;
  std::string read_error;
  const std::string content = read_text_file(source, &read_ok, &read_error);
  if (!read_ok) {
    result.error = read_error;
    return result;
  }
  RecipeLoadResult loaded = parse_recipe_text(content);
  if (!loaded.ok) {
    result.error = loaded.error;
    return result;
  }
  return save_recipe(paths, std::move(loaded.recipe));
}

RecipeFileCheck check_recipe_file(const RecipeFile& file, const std::string& selected_path) {
  return make_file_check(file, selected_path, true);
}

RecipePlaybackCheck check_recipe_files(const Recipe& recipe,
                                       const std::vector<std::string>& selected_paths) {
  RecipePlaybackCheck result;
  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.ok = false;
    result.error = validation.error;
    return result;
  }

  std::vector<std::string> problems;
  result = check_recipe_files_unchecked(recipe, selected_paths, true, &problems);
  result.ok = problems.empty();
  result.error = join_problems(problems);
  return result;
}

RecipePlaybackCheck check_recipe_playback(const Recipe& recipe,
                                          const DeviceSnapshot& current,
                                          bool verify_files,
                                          const std::vector<std::string>& selected_paths) {
  RecipePlaybackCheck result;
  const std::vector<std::string> device_problems =
      device_match_problems(recipe, current);
  result.device_ok = device_problems.empty();
  result.device_error = join_problems(device_problems);

  const RecipeValidation validation = validate_recipe(recipe);
  if (!validation.ok) {
    result.ok = false;
    result.error = validation.error;
    return result;
  }

  std::vector<std::string> file_problems;
  RecipePlaybackCheck files = check_recipe_files_unchecked(recipe, selected_paths,
                                                           verify_files, &file_problems);
  result.files = std::move(files.files);
  result.warnings = std::move(files.warnings);

  std::vector<std::string> problems = device_problems;
  problems.insert(problems.end(), file_problems.begin(), file_problems.end());
  result.ok = problems.empty();
  result.error = join_problems(problems);
  return result;
}

RecipeStepModeRequirement recipe_step_mode_requirement(const RecipeStep& step) {
  if (step.tool == "liuguang_backup" || step.tool == "liuguang_flash" ||
      step.tool == "liuguang_erase") {
    return RecipeStepModeRequirement::Fastboot;
  }
  return RecipeStepModeRequirement::Any;
}

bool recipe_step_is_high_risk(const RecipeStep& step) {
  return step.tool == "liuguang_flash" || step.tool == "liuguang_erase";
}

bool recipe_has_high_risk(const Recipe& recipe) {
  return std::any_of(recipe.steps.begin(), recipe.steps.end(),
                     [](const RecipeStep& step) { return recipe_step_is_high_risk(step); });
}

std::string recipe_step_summary(const RecipeStep& step) {
  const std::string partition =
      step.arguments.is_object() ? string_or_empty(step.arguments, "partition") : "";
  if (step.tool == "liuguang_backup") {
    return "备份分区 " + partition;
  }
  if (step.tool == "liuguang_flash") {
    return "刷入镜像到 " + partition;
  }
  if (step.tool == "liuguang_erase") {
    return "擦除分区 " + partition;
  }
  if (step.tool == "liuguang_reboot") {
    const std::string target = string_or_empty(step.arguments, "target");
    if (target == "system") {
      return "重启设备到 系统";
    }
    if (target == "recovery") {
      return "重启设备到 Recovery";
    }
    if (target == "bootloader") {
      return "重启设备到 Fastboot";
    }
    if (target == "fastbootd") {
      return "重启设备到 FastbootD";
    }
    return "重启设备到 " + target;
  }
  return step.tool;
}

std::string recipe_device_match_summary(const RecipeDeviceMatch& match) {
  std::string summary;
  if (!match.model.empty()) {
    summary += "型号 " + match.model;
  }
  if (!match.codename.empty()) {
    if (!summary.empty()) {
      summary += " · ";
    }
    summary += "代号 " + match.codename;
  }
  if (!match.build.empty()) {
    if (!summary.empty()) {
      summary += " · ";
    }
    summary += "构建 " + match.build;
  }
  return summary.empty() ? "未限制机型" : summary;
}

bool append_recipe_action(std::vector<RecipeStep>& steps,
                          std::vector<RecipeFile>& files, std::string_view action,
                          const nlohmann::json& parameters, std::string_view file,
                          std::string_view sha256, std::string_view note) {
  if (!parameters.is_object()) {
    return false;
  }
  const auto string_parameter = [&parameters](const char* key) -> std::string {
    const auto found = parameters.find(key);
    if (found == parameters.end() || !found->is_string()) {
      return {};
    }
    return found->get<std::string>();
  };

  RecipeStep step;
  if (action == "flash") {
    const std::string partition = string_parameter("partition");
    const std::string image = string_parameter("image");
    const std::string file_text(file);
    if (partition.empty() || image.empty() || file_text.empty() || sha256.empty()) {
      return false;
    }
    step.tool = "liuguang_flash";
    step.arguments = {{"partition", partition}, {"image", image}};
    const bool exists = std::any_of(
        files.begin(), files.end(),
        [&file_text](const RecipeFile& existing) { return existing.path == file_text; });
    if (!exists) {
      files.push_back({file_text, std::string(sha256)});
    }
  } else if (action == "backup") {
    const std::string partition = string_parameter("partition");
    if (partition.empty()) {
      return false;
    }
    step.tool = "liuguang_backup";
    step.arguments = {{"partition", partition}};
  } else if (action == "erase") {
    const std::string partition = string_parameter("partition");
    if (partition.empty()) {
      return false;
    }
    step.tool = "liuguang_erase";
    step.arguments = {{"partition", partition}};
  } else if (action == "reboot") {
    const std::string target = string_parameter("target");
    if (target.empty()) {
      return false;
    }
    step.tool = "liuguang_reboot";
    step.arguments = {{"target", target}};
  } else {
    return false;
  }
  step.note = std::string(note);
  steps.push_back(std::move(step));
  return true;
}

}  // namespace ft::ai
