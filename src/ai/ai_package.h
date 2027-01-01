#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

namespace ft::ai {

struct PackageParseResult {
  bool ok = true;
  std::string error;
  nlohmann::json data = nlohmann::json::object();
};

// Read-only listing/inspection of a flash package. Directories and ZIP
// archives are supported; no member is extracted and no image content is
// interpreted. Entry counts and sizes are bounded so a hostile archive cannot
// make the result unbounded.
[[nodiscard]] PackageParseResult parse_flash_package(
    const std::filesystem::path& path, std::size_t limit = 400);

}  // namespace ft::ai
