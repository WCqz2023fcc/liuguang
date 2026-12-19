#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

#include "core/error.h"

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

inline bool error_context_contains(const ft::core::Error& error, std::string_view needle) {
  for (const auto& entry : error.context) {
    if (std::string_view(entry).find(needle) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}
