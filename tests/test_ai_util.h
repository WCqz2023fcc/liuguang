#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>

namespace ft::test {

class TempDir {
 public:
  TempDir() {
    static std::atomic<unsigned> counter{0};
    std::random_device device;
    path = std::filesystem::temp_directory_path() /
           ("ft-ai-" + std::to_string(device()) + "-" +
            std::to_string(++counter));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code error;
    std::filesystem::remove_all(path, error);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  std::filesystem::path path;
};

inline std::string read_text(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return {};
  }
  return std::string((std::istreambuf_iterator<char>(stream)),
                     std::istreambuf_iterator<char>());
}

inline void write_text(const std::filesystem::path& path, std::string_view content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(content.data(), static_cast<std::streamsize>(content.size()));
}

inline void create_fake_runtime(const std::filesystem::path& runtime_dir) {
  std::filesystem::create_directories(runtime_dir / "dsh" / "lib");
#ifdef _WIN32
  write_text(runtime_dir / "node.exe", "fake node");
#else
  write_text(runtime_dir / "node", "#!/bin/sh\n");
  std::filesystem::permissions(
      runtime_dir / "node",
      std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
          std::filesystem::perms::others_read,
      std::filesystem::perm_options::replace);
#endif
  write_text(runtime_dir / "dsh" / "lib" / "bin.js", "// fake dsh\n");
}

}  // namespace ft::test
