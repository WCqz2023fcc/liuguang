#include "services/tool_locator.h"

#include <system_error>
#include <utility>
#include <vector>

#include "platform/host.h"

namespace ft::services {
namespace {

bool regular_file_exists(const std::filesystem::path& path) {
  std::error_code ec;
  return std::filesystem::is_regular_file(path, ec);
}

}  // namespace

ToolLocator::ToolLocator(std::filesystem::path project_tools_dir,
                         std::filesystem::path configured_tools_dir,
                         std::string executable_suffix, ExistsFn exists)
    : project_tools_dir_(std::move(project_tools_dir)),
      configured_tools_dir_(std::move(configured_tools_dir)),
      executable_suffix_(std::move(executable_suffix)),
      exists_(std::move(exists)) {}

ToolLocator ToolLocator::for_host() {
  return ToolLocator(discover_project_tools_dir().value_or(std::filesystem::path{}),
                     configured_tools_dir_from_env(), platform::executable_suffix());
}

std::string ToolLocator::resolve(std::string_view tool_name,
                                 const std::optional<std::string>& explicit_path) const {
  if (explicit_path.has_value()) {
    return *explicit_path;
  }

  const std::string file_name = std::string(tool_name) + executable_suffix_;
  const auto exists = [this](const std::filesystem::path& path) {
    return exists_ ? exists_(path) : regular_file_exists(path);
  };

  if (!project_tools_dir_.empty()) {
    const std::filesystem::path candidate = project_tools_dir_ / file_name;
    if (exists(candidate)) {
      return platform::path_to_utf8(candidate);
    }
  }
  if (!configured_tools_dir_.empty()) {
    const std::filesystem::path candidate = configured_tools_dir_ / file_name;
    if (exists(candidate)) {
      return platform::path_to_utf8(candidate);
    }
  }
  return std::string(tool_name);
}

std::optional<std::filesystem::path> ToolLocator::discover_project_tools_dir() {
  std::vector<std::filesystem::path> starts;
  std::error_code ec;
  const std::filesystem::path cwd = std::filesystem::current_path(ec);
  if (!ec) {
    starts.push_back(cwd);
  }
  if (const auto executable = platform::current_executable(); executable.has_value()) {
    starts.push_back(executable->parent_path());
  }

  for (const auto& start : starts) {
    std::filesystem::path dir = start;
    for (int depth = 0; depth < 16; ++depth) {
      const std::filesystem::path candidate =
          dir / "tools" / "platform-tools" / platform::platform_tools_subdir();
      if (std::filesystem::is_directory(candidate, ec)) {
        return candidate;
      }
      const std::filesystem::path parent = dir.parent_path();
      if (parent == dir) {
        break;
      }
      dir = parent;
    }
  }
  return std::nullopt;
}

std::filesystem::path ToolLocator::configured_tools_dir_from_env() {
  const auto value = platform::environment_variable_utf8("FT_PLATFORM_TOOLS_DIR");
  if (!value.has_value() || value->empty()) {
    return {};
  }
  return platform::path_from_utf8(*value);
}

}  // namespace ft::services
