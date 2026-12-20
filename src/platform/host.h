#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace ft::platform {

// Folder name under tools/platform-tools for the current host.
// Returns "linux", "windows" or "macos".
std::string platform_tools_subdir();

// Executable suffix for the current host: ".exe" on Windows, empty otherwise.
std::string executable_suffix();

// Absolute path of the running executable when it can be determined.
std::optional<std::filesystem::path> current_executable();

// UTF-8 conversion used when paths cross into the process runner.
std::string path_to_utf8(const std::filesystem::path& path);
std::filesystem::path path_from_utf8(std::string_view text);

// UTF-8 environment lookup. Returns nullopt when the variable is not set.
std::optional<std::string> environment_variable_utf8(std::string_view name);

}  // namespace ft::platform
