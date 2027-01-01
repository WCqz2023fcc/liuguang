#include "ai/ai_paths.h"

#include <system_error>

#include "platform/host.h"

namespace ft::ai {
namespace {

bool runtime_files_present(const std::filesystem::path& runtime_dir) {
  std::error_code error;
  return std::filesystem::is_regular_file(
             runtime_dir / ("node" + platform::executable_suffix()), error) &&
         std::filesystem::is_regular_file(runtime_dir / "dsh" / "lib" / "bin.js", error);
}

}  // namespace

Paths Paths::for_data_dir(std::filesystem::path root) {
  Paths paths;
  if (!root.empty()) {
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(root, error);
    paths.data_dir = error ? std::move(root) : absolute.lexically_normal();
  }
  return paths;
}

std::filesystem::path Paths::ai_dir() const { return data_dir / "ai"; }

std::filesystem::path Paths::settings_file() const { return ai_dir() / "settings.json"; }

std::filesystem::path Paths::api_key_file() const { return ai_dir() / "api-key.txt"; }

std::filesystem::path Paths::device_token_file() const {
  return ai_dir() / "device-token";
}

std::filesystem::path Paths::runtime_dir() const {
  const std::filesystem::path local = ai_dir() / "dsh-runtime";
  if (!bundled_ai_dir.empty() && !runtime_files_present(local)) {
    const std::filesystem::path bundled = bundled_ai_dir / "dsh-runtime";
    if (runtime_files_present(bundled)) {
      return bundled;
    }
  }
  return local;
}

std::filesystem::path Paths::runtime_node() const {
  return runtime_dir() / ("node" + platform::executable_suffix());
}

std::filesystem::path Paths::runtime_dsh_bin() const {
  return runtime_dir() / "dsh" / "lib" / "bin.js";
}

std::filesystem::path Paths::dsh_home() const { return ai_dir() / "dsh-home"; }

std::filesystem::path Paths::profile_dir() const {
  return dsh_home() / "profiles" / "liuguang";
}

std::filesystem::path Paths::workspace_dir() const {
  return ai_dir() / "workspace";
}

std::filesystem::path Paths::uploads_dir() const {
  return workspace_dir() / "uploads";
}

std::filesystem::path Paths::backups_dir() const {
  return workspace_dir() / "backups";
}

std::filesystem::path Paths::sessions_dir() const {
  return dsh_home() / "sessions";
}

std::filesystem::path Paths::overlay_file() const {
  return ai_dir() / "run" / "model-patch.json";
}

std::filesystem::path Paths::tool_log_file() const {
  return ai_dir() / "tool-calls.jsonl";
}

std::filesystem::path Paths::ai_log_file() const {
  return ai_dir() / "ai.log";
}

std::filesystem::path Paths::device_book_file() const {
  return data_dir / "device-book.jsonl";
}

std::filesystem::path Paths::recipes_dir() const { return data_dir / "recipes"; }

std::filesystem::path Paths::diagnostics_dir() const { return data_dir / "diagnostics"; }

bool Paths::runtime_ready() const {
  return runtime_files_present(runtime_dir());
}

std::string Paths::runtime_problem() const {
  if (runtime_ready()) {
    return {};
  }
  return "未找到流光自带的 AI 运行时，请使用包含 AI 运行时的发布包，"
         "或在开发环境运行 scripts/prepare-ai-runtime.sh";
}

std::filesystem::path find_bundled_ai_dir() {
  const auto is_bundle = [](const std::filesystem::path& candidate) {
    return runtime_files_present(candidate / "dsh-runtime");
  };
  if (const auto configured =
          platform::environment_variable_utf8("LIUGUANG_AI_BUNDLE_DIR");
      configured.has_value() && !configured->empty()) {
    const std::filesystem::path candidate = platform::path_from_utf8(*configured);
    if (is_bundle(candidate)) {
      return candidate.lexically_normal();
    }
    // An explicit override is authoritative: a typo must not silently use a
    // different runtime.
    return {};
  }
  const auto executable = platform::current_executable();
  if (!executable.has_value()) {
    return {};
  }
  const std::filesystem::path parent = executable->parent_path();
  const std::filesystem::path candidates[] = {
      parent / "ai",
      parent / ".." / "ai",
      parent / ".." / "share" / "liuguang" / "ai",
  };
  for (const std::filesystem::path& candidate : candidates) {
    if (is_bundle(candidate)) {
      return candidate.lexically_normal();
    }
  }
  return {};
}

void seed_bundled_home(const Paths& paths) {
  if (paths.bundled_ai_dir.empty()) {
    return;
  }
  const std::filesystem::path source = paths.bundled_ai_dir / "dsh-home";
  const std::filesystem::path destination = paths.dsh_home();
  std::error_code error;
  if (!std::filesystem::is_directory(source, error) ||
      std::filesystem::exists(destination, error)) {
    return;
  }
  std::filesystem::create_directories(destination.parent_path(), error);
  if (error) {
    return;
  }
  std::filesystem::copy(source, destination,
                        std::filesystem::copy_options::recursive, error);
  if (error) {
    std::error_code cleanup_error;
    std::filesystem::remove_all(destination, cleanup_error);
  }
}

}  // namespace ft::ai
