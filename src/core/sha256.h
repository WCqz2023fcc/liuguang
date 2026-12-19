#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "core/result.h"

namespace ft::core {

// Incremental SHA-256 (FIPS 180-4). finish_hex() may be called once.
class Sha256 {
 public:
  Sha256();
  void update(const void* data, std::size_t size);
  void update(std::string_view data);
  std::string finish_hex();

 private:
  void transform(const std::uint8_t* block);
  std::uint32_t state_[8];
  std::uint64_t bit_count_ = 0;
  std::uint8_t buffer_[64]{};
  std::size_t buffer_size_ = 0;
  bool finished_ = false;
};

std::string sha256_hex(std::string_view data);

struct FileFingerprint {
  std::uintmax_t size = 0;
  std::string sha256;
};

// Reads the file as binary and computes its size and SHA-256. I/O failures
// are reported as ErrorCode::IoError.
Result<FileFingerprint> fingerprint_file(const std::filesystem::path& path);

}  // namespace ft::core
