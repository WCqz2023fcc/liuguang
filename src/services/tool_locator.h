#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ft::services {

// Resolves adb/fastboot without hard-coding a developer's directory layout.
//
// Automatic lookup (when no explicit --adb-path/--fastboot-path value is
// supplied):
//   1. project-local tools/platform-tools/<host platform>/
//   2. FT_PLATFORM_TOOLS_DIR/
//   3. the bare command name, which is searched on PATH by the process runner
class ToolLocator {
 public:
  using ExistsFn = std::function<bool(const std::filesystem::path&)>;

  ToolLocator(std::filesystem::path project_tools_dir,
              std::filesystem::path configured_tools_dir, std::string executable_suffix,
              ExistsFn exists = {});

  [[nodiscard]] static ToolLocator for_host();

  // explicit_path is nullopt when the user did not pass a per-tool path.
  // An explicitly supplied path always wins, including an empty one.
  [[nodiscard]] std::string resolve(std::string_view tool_name,
                                    const std::optional<std::string>& explicit_path) const;

 private:
  [[nodiscard]] static std::optional<std::filesystem::path> discover_project_tools_dir();
  [[nodiscard]] static std::filesystem::path configured_tools_dir_from_env();

  std::filesystem::path project_tools_dir_;
  std::filesystem::path configured_tools_dir_;
  std::string executable_suffix_;
  ExistsFn exists_;
};

}  // namespace ft::services
