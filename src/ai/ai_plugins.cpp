#include "ai/ai_plugins.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <fstream>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "ai/ai_profile.h"
#include "platform/host.h"

namespace ft::ai {
namespace {

constexpr const char* kPromptBundleName = "liuguang-dsh-assistant-prompt";
constexpr const char* kToolBundleName = "liuguang-dsh-tools";
constexpr const char* kSessionPatchId = "session-persistence-jsonl";
constexpr std::size_t kMaxImportFiles = 5000;
constexpr std::uintmax_t kMaxImportBytes = 100ULL * 1024ULL * 1024ULL;

std::string read_file(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

bool write_text_file(const std::filesystem::path& path, const std::string& content,
                     std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    *error = "无法创建目录 " + path.parent_path().string() + "：" + ec.message();
    return false;
  }
  const std::filesystem::path temporary = path.string() + ".tmp";
  {
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) {
      *error = "无法写入 " + path.string();
      return false;
    }
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!stream) {
      *error = "写入失败 " + path.string();
      return false;
    }
  }
  std::filesystem::rename(temporary, path, ec);
  if (ec) {
    // Windows cannot rename over an existing file. Replace it explicitly; the
    // temporary file is complete before this point.
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
    std::error_code second;
    std::filesystem::rename(temporary, path, second);
    if (second) {
      std::error_code cleanup;
      std::filesystem::remove(temporary, cleanup);
      *error = "无法写入 " + path.string() + "：" + second.message();
      return false;
    }
  }
  return true;
}

bool parse_json(const std::filesystem::path& path, nlohmann::json* document,
                std::string* error) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    *error = "找不到文件 " + path.string();
    return false;
  }
  try {
    *document = nlohmann::json::parse(read_file(path));
  } catch (const std::exception& exception) {
    *error = "解析 " + path.string() + " 失败：" + exception.what();
    return false;
  }
  return true;
}

bool safe_package_name(std::string_view name) {
  if (name.empty() || name.size() > 214 || name.front() == '.' ||
      name.front() == '/') {
    return false;
  }
  const std::size_t slash = name.find('/');
  if (slash == std::string_view::npos) {
    for (const char character : name) {
      const unsigned char value = static_cast<unsigned char>(character);
      if (!(std::isalnum(value) != 0 || character == '-' || character == '_' ||
            character == '.')) {
        return false;
      }
    }
    return true;
  }
  if (name.front() != '@' || slash + 1 >= name.size() ||
      name.find('/', slash + 1) != std::string_view::npos) {
    return false;
  }
  if (slash < 2) {
    return false;
  }
  for (const std::string_view part :
       {name.substr(1, slash - 1), name.substr(slash + 1)}) {
    if (part.empty() || part == "." || part == "..") {
      return false;
    }
    for (const char character : part) {
      const unsigned char value = static_cast<unsigned char>(character);
      if (!(std::isalnum(value) != 0 || character == '-' || character == '_' ||
            character == '.')) {
        return false;
      }
    }
  }
  return true;
}

bool read_bundle_patch_files(const nlohmann::json& manifest,
                             std::vector<std::string>* files) {
  files->clear();
  if (!manifest.is_object()) {
    return false;
  }
  const auto dsh = manifest.find("dsh");
  if (dsh == manifest.end() || !dsh->is_object()) {
    return false;
  }
  const auto bundle = dsh->find("bundle");
  if (bundle == dsh->end() || !bundle->is_object()) {
    return false;
  }
  const auto patch = bundle->find("patch");
  if (patch == bundle->end()) {
    return false;
  }
  if (patch->is_string()) {
    files->push_back(patch->get<std::string>());
  } else if (patch->is_array()) {
    for (const auto& item : *patch) {
      if (!item.is_string()) {
        files->clear();
        return false;
      }
      files->push_back(item.get<std::string>());
    }
  }
  return !files->empty();
}

bool safe_relative_path(std::string_view value) {
  if (value.empty() || value.front() == '/') {
    return false;
  }
  const std::filesystem::path path = platform::path_from_utf8(std::string(value));
  if (path.is_absolute()) {
    return false;
  }
  for (const auto& component : path) {
    if (component == "..") {
      return false;
    }
  }
  return true;
}

bool validate_bundle_files(const std::filesystem::path& package_dir,
                           const std::vector<std::string>& files,
                           std::string* error) {
  for (const std::string& file : files) {
    if (!safe_relative_path(file)) {
      *error = "插件补丁路径无效：" + file;
      return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(package_dir / platform::path_from_utf8(file),
                                          ec)) {
      *error = "插件缺少补丁文件：" + file;
      return false;
    }
  }
  return true;
}

void load_locale_metadata(const std::filesystem::path& package_dir,
                          std::string* title, std::string* description) {
  for (const char* locale : {"zh.json", "zh-CN.json", "en.json"}) {
    const std::filesystem::path file = package_dir / "locale" / locale;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
      continue;
    }
    try {
      const nlohmann::json document = nlohmann::json::parse(read_file(file));
      const auto meta = document.find("meta");
      if (meta == document.end() || !meta->is_object()) {
        continue;
      }
      const auto title_value = meta->find("title");
      if (title_value != meta->end() && title_value->is_string() &&
          !title_value->get<std::string>().empty()) {
        *title = title_value->get<std::string>();
      }
      const auto description_value = meta->find("description");
      if (description_value != meta->end() && description_value->is_string() &&
          !description_value->get<std::string>().empty()) {
        *description = description_value->get<std::string>();
      }
      if (!title->empty() || !description->empty()) {
        return;
      }
    } catch (const std::exception&) {
      continue;
    }
  }
}

std::filesystem::path runtime_dsh_root(const Paths& paths) {
  return paths.runtime_dsh_bin().parent_path().parent_path();
}

bool runtime_has_package(const Paths& paths, const std::string& name) {
  std::error_code ec;
  return std::filesystem::is_regular_file(
      runtime_dsh_root(paths) / "node_modules" / platform::path_from_utf8(name) /
          "package.json",
      ec);
}

std::filesystem::path resolve_package_dir(const Paths& paths,
                                          const std::string& name) {
  std::error_code ec;
  const std::filesystem::path runtime_dir =
      runtime_dsh_root(paths) / "node_modules" / platform::path_from_utf8(name);
  if (std::filesystem::is_regular_file(runtime_dir / "package.json", ec)) {
    return runtime_dir;
  }
  const std::filesystem::path profile_dir =
      paths.profile_dir() / "node_modules" / platform::path_from_utf8(name);
  if (std::filesystem::is_regular_file(profile_dir / "package.json", ec)) {
    return profile_dir;
  }
  return {};
}

bool is_runtime_builtin(std::string_view name) {
  return name == "@deepseek-ai/dsh-base" || name == "@deepseek-ai/dsh-headless";
}

std::vector<std::string> selected_bundles(const nlohmann::json& manifest) {
  std::vector<std::string> bundles;
  if (!manifest.is_object()) {
    return bundles;
  }
  const auto dsh = manifest.find("dsh");
  if (dsh == manifest.end() || !dsh->is_object()) {
    return bundles;
  }
  const auto profile = dsh->find("profile");
  if (profile == dsh->end() || !profile->is_object()) {
    return bundles;
  }
  const auto list = profile->find("bundles");
  if (list == profile->end() || !list->is_array()) {
    return bundles;
  }
  for (const auto& item : *list) {
    if (item.is_string()) {
      bundles.push_back(item.get<std::string>());
    }
  }
  return bundles;
}

DshPluginInfo describe_plugin(const Paths& paths, const std::string& name,
                              const std::filesystem::path& package_dir,
                              bool selected) {
  DshPluginInfo info;
  info.name = name;
  info.title = name;
  info.installed = !package_dir.empty();
  info.enabled = selected;
  info.required = is_required_dsh_plugin(name);
  info.prompt = is_prompt_dsh_plugin(name);
  if (info.required) {
    info.lock_reason = "流光必需插件，不能禁用";
  }
  if (package_dir.empty()) {
    info.enabled = false;
    info.error = "未找到插件包（package.json），请重新安装或禁用";
    return info;
  }
  nlohmann::json manifest;
  std::string error;
  if (!parse_json(package_dir / "package.json", &manifest, &error)) {
    info.error = error;
    return info;
  }
  if (manifest.is_object()) {
    if (manifest.contains("version") && manifest["version"].is_string()) {
      info.version = manifest["version"].get<std::string>();
    }
    if (manifest.contains("description") && manifest["description"].is_string()) {
      info.description = manifest["description"].get<std::string>();
    }
    if (manifest.contains("name") && manifest["name"].is_string()) {
      const std::string package_name = manifest["name"].get<std::string>();
      if (!package_name.empty()) {
        info.title = package_name;
      }
    }
  }
  load_locale_metadata(package_dir, &info.title, &info.description);
  std::vector<std::string> patch_files;
  if (!read_bundle_patch_files(manifest, &patch_files)) {
    info.error = "package.json 未声明有效的 dsh.bundle.patch，不是 DSH 插件 bundle";
  } else if (!validate_bundle_files(package_dir, patch_files, &error)) {
    info.error = error;
  }
  if (info.prompt) {
    info.enabled = selected && info.installed &&
                   assistant_prompt_switch_enabled(paths);
  }
  return info;
}

void scan_profile_packages(const Paths& paths,
                           std::vector<std::pair<std::string, std::filesystem::path>>* output) {
  const std::filesystem::path node_modules = paths.profile_dir() / "node_modules";
  std::error_code ec;
  if (!std::filesystem::is_directory(node_modules, ec)) {
    return;
  }
  const auto inspect = [&](const std::filesystem::path& dir, const std::string& fallback) {
    std::error_code local_ec;
    if (!std::filesystem::is_regular_file(dir / "package.json", local_ec)) {
      return;
    }
    nlohmann::json manifest;
    std::string error;
    if (!parse_json(dir / "package.json", &manifest, &error) || !manifest.is_object()) {
      return;
    }
    std::string name = fallback;
    if (manifest.contains("name") && manifest["name"].is_string()) {
      name = manifest["name"].get<std::string>();
    }
    if (!safe_package_name(name) || is_runtime_builtin(name)) {
      return;
    }
    std::vector<std::string> patch_files;
    if (!read_bundle_patch_files(manifest, &patch_files)) {
      return;
    }
    output->emplace_back(std::move(name), dir);
  };
  for (std::filesystem::directory_iterator iterator(
           node_modules, std::filesystem::directory_options::skip_permission_denied, ec),
       end;
       iterator != end; iterator.increment(ec)) {
    if (ec) {
      break;
    }
    const std::string entry_name = iterator->path().filename().string();
    if (entry_name.empty() || entry_name.front() == '.') {
      continue;
    }
    if (entry_name.front() == '@') {
      std::error_code scope_ec;
      if (!iterator->is_directory(scope_ec)) {
        continue;
      }
      for (std::filesystem::directory_iterator child(
               iterator->path(),
               std::filesystem::directory_options::skip_permission_denied, scope_ec),
           child_end;
           child != child_end; child.increment(scope_ec)) {
        if (scope_ec) {
          break;
        }
        const std::string package_name =
            entry_name + "/" + child->path().filename().string();
        inspect(child->path(), package_name);
      }
    } else {
      inspect(iterator->path(), entry_name);
    }
  }
}

bool copy_plugin_tree(const std::filesystem::path& source,
                      const std::filesystem::path& destination,
                      std::string* error) {
  std::error_code ec;
  std::size_t file_count = 0;
  std::uintmax_t total_bytes = 0;
  for (std::filesystem::recursive_directory_iterator iterator(
           source, std::filesystem::directory_options::skip_permission_denied, ec),
       end;
       iterator != end; iterator.increment(ec)) {
    if (ec) {
      *error = "读取插件目录失败：" + ec.message();
      return false;
    }
    const std::string relative =
        std::filesystem::relative(iterator->path(), source, ec).generic_string();
    if (ec) {
      *error = "读取插件目录失败：" + ec.message();
      return false;
    }
    const std::filesystem::path relative_path = platform::path_from_utf8(relative);
    const std::string first = relative_path.begin() == relative_path.end()
                                  ? std::string()
                                  : relative_path.begin()->string();
    if (first == ".git" || first == "test") {
      if (iterator->is_directory(ec)) {
        iterator.disable_recursion_pending();
      }
      continue;
    }
    if (iterator->is_symlink(ec)) {
      if (iterator->is_directory(ec)) {
        iterator.disable_recursion_pending();
      }
      continue;
    }
    if (!iterator->is_regular_file(ec)) {
      continue;
    }
    const std::uintmax_t size = iterator->file_size(ec);
    if (ec) {
      *error = "读取插件文件大小失败：" + ec.message();
      return false;
    }
    if (++file_count > kMaxImportFiles || total_bytes + size > kMaxImportBytes) {
      *error = "插件目录过大（最多 5000 个文件、100 MiB）";
      return false;
    }
    total_bytes += size;
    const std::filesystem::path target = destination / relative_path;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
      *error = "无法创建插件目录：" + ec.message();
      return false;
    }
    std::filesystem::copy_file(iterator->path(), target,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
      *error = "复制插件文件失败：" + ec.message();
      return false;
    }
  }
  return true;
}

bool profile_has_bundle(const nlohmann::json& manifest, const std::string& name) {
  const std::vector<std::string> bundles = selected_bundles(manifest);
  return std::find(bundles.begin(), bundles.end(), name) != bundles.end();
}

void set_bundle_selected(nlohmann::json* manifest, const std::string& name,
                         bool enabled) {
  if (!manifest->is_object()) {
    *manifest = nlohmann::json::object();
  }
  if (!manifest->contains("dsh") || !(*manifest)["dsh"].is_object()) {
    (*manifest)["dsh"] = nlohmann::json::object();
  }
  if (!(*manifest)["dsh"].contains("profile") ||
      !(*manifest)["dsh"]["profile"].is_object()) {
    (*manifest)["dsh"]["profile"] = nlohmann::json::object();
  }
  std::vector<std::string> bundles =
      selected_bundles(*manifest);
  if (enabled) {
    if (std::find(bundles.begin(), bundles.end(), name) == bundles.end()) {
      bundles.push_back(name);
    }
  } else {
    bundles.erase(std::remove(bundles.begin(), bundles.end(), name), bundles.end());
  }
  (*manifest)["dsh"]["profile"]["bundles"] = bundles;
}

}  // namespace

bool is_required_dsh_plugin(std::string_view name) {
  return name == kToolBundleName || name == "@deepseek-ai/dsh-base" ||
         name == "@deepseek-ai/dsh-headless";
}

bool is_prompt_dsh_plugin(std::string_view name) {
  return name == kPromptBundleName;
}

DshPluginListResult list_profile_plugins(const Paths& paths) {
  DshPluginListResult result;
  try {
    const std::filesystem::path manifest_path = paths.profile_dir() / "package.json";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(manifest_path, ec)) {
      return result;
    }
    nlohmann::json manifest;
    std::string error;
    if (!parse_json(manifest_path, &manifest, &error)) {
      result.ok = false;
      result.error = error;
      return result;
    }
    if (!manifest.is_object()) {
      result.ok = false;
      result.error = "AI 运行时配置清单必须是 JSON 对象";
      return result;
    }
    const std::vector<std::string> bundles = selected_bundles(manifest);
    std::set<std::string> seen;
    for (const std::string& name : bundles) {
      if (is_runtime_builtin(name) || seen.count(name) != 0) {
        continue;
      }
      if (!safe_package_name(name)) {
        DshPluginInfo info;
        info.name = name;
        info.title = name;
        info.enabled = true;
        info.error = "插件 package 名称无效";
        result.plugins.push_back(std::move(info));
        seen.insert(name);
        continue;
      }
      result.plugins.push_back(
          describe_plugin(paths, name, resolve_package_dir(paths, name), true));
      seen.insert(name);
    }
    std::vector<std::pair<std::string, std::filesystem::path>> local;
    scan_profile_packages(paths, &local);
    std::sort(local.begin(), local.end(),
              [](const auto& left, const auto& right) {
                return left.first < right.first;
              });
    for (const auto& [name, dir] : local) {
      if (seen.count(name) != 0) {
        continue;
      }
      result.plugins.push_back(describe_plugin(paths, name, dir, false));
      seen.insert(name);
    }
  } catch (const std::exception& exception) {
    result.ok = false;
    result.error = std::string("读取 DSH 插件列表失败：") + exception.what();
  } catch (...) {
    result.ok = false;
    result.error = "读取 DSH 插件列表失败";
  }
  return result;
}

DshPluginResult set_dsh_plugin_enabled(const Paths& paths, std::string_view name_view,
                                       bool enabled) {
  DshPluginResult result;
  const std::string name(name_view);
  result.name = name;
  if (!safe_package_name(name)) {
    result.ok = false;
    result.error = "插件名称无效";
    return result;
  }
  if (is_required_dsh_plugin(name)) {
    result.ok = false;
    result.error = "流光内置插件不能禁用";
    return result;
  }
  try {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(paths.profile_dir() / "package.json", ec)) {
      const ProfileResult profile = ensure_profile(paths);
      if (!profile.ok) {
        result.ok = false;
        result.error = profile.error;
        return result;
      }
    }
    const std::filesystem::path manifest_path = paths.profile_dir() / "package.json";
    nlohmann::json manifest;
    std::string error;
    if (!parse_json(manifest_path, &manifest, &error) || !manifest.is_object()) {
      result.ok = false;
      result.error = error.empty() ? "AI 运行时配置清单必须是 JSON 对象" : error;
      return result;
    }
    if (is_prompt_dsh_plugin(name)) {
      const std::filesystem::path dir = resolve_package_dir(paths, name);
      if (enabled && dir.empty()) {
        result.ok = false;
        result.error = "提示词插件未安装，请先保存 AI 助手设置或重新安装插件包";
        return result;
      }
      if (enabled && !profile_has_bundle(manifest, name)) {
        set_bundle_selected(&manifest, name, true);
        if (!write_text_file(manifest_path, manifest.dump(2) + "\n", &error)) {
          result.ok = false;
          result.error = error;
          return result;
        }
      }
      const ProfileResult changed = set_assistant_prompt_enabled(paths, enabled);
      if (!changed.ok) {
        result.ok = false;
        result.error = changed.error;
      }
      return result;
    }
    if (enabled) {
      const std::filesystem::path dir = resolve_package_dir(paths, name);
      if (dir.empty()) {
        result.ok = false;
        result.error = "未找到插件包 " + name + "，请先重新导入或安装";
        return result;
      }
      nlohmann::json plugin_manifest;
      if (!parse_json(dir / "package.json", &plugin_manifest, &error) ||
          !plugin_manifest.is_object()) {
        result.ok = false;
        result.error = error.empty() ? "插件 package.json 无效" : error;
        return result;
      }
      std::vector<std::string> patch_files;
      if (!read_bundle_patch_files(plugin_manifest, &patch_files) ||
          !validate_bundle_files(dir, patch_files, &error)) {
        result.ok = false;
        result.error = error.empty() ? "插件未声明有效的 dsh.bundle.patch" : error;
        return result;
      }
      if (!profile_has_bundle(manifest, name)) {
        set_bundle_selected(&manifest, name, true);
        if (!write_text_file(manifest_path, manifest.dump(2) + "\n", &error)) {
          result.ok = false;
          result.error = error;
          return result;
        }
      }
      return result;
    }
    if (profile_has_bundle(manifest, name)) {
      set_bundle_selected(&manifest, name, false);
      if (!write_text_file(manifest_path, manifest.dump(2) + "\n", &error)) {
        result.ok = false;
        result.error = error;
      }
    }
    return result;
  } catch (const std::exception& exception) {
    result.ok = false;
    result.error = std::string("修改 DSH 插件状态失败：") + exception.what();
    return result;
  } catch (...) {
    result.ok = false;
    result.error = "修改 DSH 插件状态失败";
    return result;
  }
}

DshPluginResult import_dsh_plugin(const Paths& paths,
                                  const std::filesystem::path& source) {
  DshPluginResult result;
  try {
    std::error_code ec;
    if (!std::filesystem::is_directory(source, ec)) {
      result.ok = false;
      result.error = "仅支持导入解压后的本地插件目录（包含 package.json 与 dsh.bundle）；"
                     "暂不支持直接导入 zip/tgz 压缩包";
      return result;
    }
    nlohmann::json plugin_manifest;
    std::string error;
    if (!parse_json(source / "package.json", &plugin_manifest, &error) ||
        !plugin_manifest.is_object()) {
      result.ok = false;
      result.error = error.empty() ? "插件目录缺少有效的 package.json" : error;
      return result;
    }
    if (!plugin_manifest.contains("name") ||
        !plugin_manifest["name"].is_string()) {
      result.ok = false;
      result.error = "插件 package.json 缺少 name";
      return result;
    }
    const std::string name = plugin_manifest["name"].get<std::string>();
    result.name = name;
    if (!safe_package_name(name)) {
      result.ok = false;
      result.error = "插件 package 名称无效";
      return result;
    }
    if (is_required_dsh_plugin(name) || is_prompt_dsh_plugin(name)) {
      result.ok = false;
      result.error = "不能导入或覆盖流光内置插件：" + name;
      return result;
    }
    if (runtime_has_package(paths, name)) {
      result.ok = false;
      result.error = "AI 运行时已提供同名插件，无法通过本地目录覆盖：" + name;
      return result;
    }
    std::vector<std::string> patch_files;
    if (!read_bundle_patch_files(plugin_manifest, &patch_files)) {
      result.ok = false;
      result.error = "插件 package.json 未声明有效的 dsh.bundle.patch";
      return result;
    }
    if (!validate_bundle_files(source, patch_files, &error)) {
      result.ok = false;
      result.error = error;
      return result;
    }
    ProfileResult profile = ensure_profile(paths);
    if (!profile.ok) {
      result.ok = false;
      result.error = profile.error;
      return result;
    }
    const std::filesystem::path destination =
        paths.profile_dir() / "node_modules" / platform::path_from_utf8(name);
    const std::filesystem::path staging =
        destination.parent_path() /
        (destination.filename().string() + ".import");
    std::filesystem::remove_all(staging, ec);
    if (ec) {
      result.ok = false;
      result.error = "无法清理旧的插件暂存目录：" + ec.message();
      return result;
    }
    std::filesystem::create_directories(staging, ec);
    if (ec) {
      result.ok = false;
      result.error = "无法创建插件安装目录：" + ec.message();
      return result;
    }
    if (!copy_plugin_tree(source, staging, &error)) {
      std::error_code cleanup;
      std::filesystem::remove_all(staging, cleanup);
      result.ok = false;
      result.error = error;
      return result;
    }
    if (!validate_bundle_files(staging, patch_files, &error)) {
      std::error_code cleanup;
      std::filesystem::remove_all(staging, cleanup);
      result.ok = false;
      result.error = error;
      return result;
    }
    std::filesystem::remove_all(destination, ec);
    if (ec) {
      std::error_code cleanup;
      std::filesystem::remove_all(staging, cleanup);
      result.ok = false;
      result.error = "无法替换旧插件目录：" + ec.message();
      return result;
    }
    std::filesystem::rename(staging, destination, ec);
    if (ec) {
      std::error_code cleanup;
      std::filesystem::remove_all(staging, cleanup);
      result.ok = false;
      result.error = "无法安装插件：" + ec.message();
      return result;
    }
    const std::filesystem::path manifest_path = paths.profile_dir() / "package.json";
    nlohmann::json manifest;
    if (!parse_json(manifest_path, &manifest, &error) || !manifest.is_object()) {
      result.ok = false;
      result.error = error.empty() ? "AI 运行时配置清单无效" : error;
      return result;
    }
    if (!profile_has_bundle(manifest, name)) {
      set_bundle_selected(&manifest, name, true);
      if (!write_text_file(manifest_path, manifest.dump(2) + "\n", &error)) {
        result.ok = false;
        result.error = "插件文件已复制，但写入 profile 配置失败：" + error;
        return result;
      }
    }
    return result;
  } catch (const std::exception& exception) {
    result.ok = false;
    result.error = std::string("导入 DSH 插件失败：") + exception.what();
    return result;
  } catch (...) {
    result.ok = false;
    result.error = "导入 DSH 插件失败";
    return result;
  }
}

}  // namespace ft::ai
