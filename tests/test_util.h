#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#ifndef FT_TEST_FIXTURE_DIR
#error "FT_TEST_FIXTURE_DIR must be defined by the build system"
#endif

inline std::string read_fixture(const char* name) {
  const std::filesystem::path path = std::filesystem::path(FT_TEST_FIXTURE_DIR) / name;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw std::runtime_error("cannot open fixture: " + path.string());
  }
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
