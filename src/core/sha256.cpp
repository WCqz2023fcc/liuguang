#include "core/sha256.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#include "core/error.h"

namespace ft::core {
namespace {

constexpr std::array<std::uint32_t, 64> kRoundConstants{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
    0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
    0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
    0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
    0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
    0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
    0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};

std::uint32_t rotate_right(std::uint32_t value, std::uint32_t bits) {
  return (value >> bits) | (value << (32u - bits));
}

std::string to_hex(const std::uint8_t* bytes, std::size_t size) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.resize(size * 2);
  for (std::size_t i = 0; i < size; ++i) {
    out[i * 2] = kHex[bytes[i] >> 4u];
    out[i * 2 + 1] = kHex[bytes[i] & 0x0Fu];
  }
  return out;
}

core::Error file_error(std::string message, std::string context_value = {}) {
  std::vector<std::string> context;
  if (!context_value.empty()) {
    context.emplace_back("filesystem: " + std::move(context_value));
  }
  return core::Error{core::ErrorCode::IoError,
                     std::move(message),
                     "check that the file exists and is readable",
                     std::move(context)};
}

}  // namespace

Sha256::Sha256()
    : state_{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
             0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u} {}

void Sha256::update(const void* data, std::size_t size) {
  if (size == 0) {
    return;
  }
  const auto* input = static_cast<const std::uint8_t*>(data);
  bit_count_ += static_cast<std::uint64_t>(size) * 8u;
  while (size > 0) {
    const std::size_t take = std::min(size, sizeof(buffer_) - buffer_size_);
    std::memcpy(buffer_ + buffer_size_, input, take);
    buffer_size_ += take;
    input += take;
    size -= take;
    if (buffer_size_ == sizeof(buffer_)) {
      transform(buffer_);
      buffer_size_ = 0;
    }
  }
}

void Sha256::update(std::string_view data) {
  update(data.data(), data.size());
}

void Sha256::transform(const std::uint8_t* block) {
  std::array<std::uint32_t, 64> words{};
  for (std::size_t i = 0; i < 16; ++i) {
    const std::size_t offset = i * 4;
    words[i] = (static_cast<std::uint32_t>(block[offset]) << 24u) |
               (static_cast<std::uint32_t>(block[offset + 1]) << 16u) |
               (static_cast<std::uint32_t>(block[offset + 2]) << 8u) |
               static_cast<std::uint32_t>(block[offset + 3]);
  }
  for (std::size_t i = 16; i < words.size(); ++i) {
    const std::uint32_t s0 =
        rotate_right(words[i - 15], 7u) ^ rotate_right(words[i - 15], 18u) ^
        (words[i - 15] >> 3u);
    const std::uint32_t s1 =
        rotate_right(words[i - 2], 17u) ^ rotate_right(words[i - 2], 19u) ^
        (words[i - 2] >> 10u);
    words[i] = words[i - 16] + s0 + words[i - 7] + s1;
  }

  std::uint32_t a = state_[0];
  std::uint32_t b = state_[1];
  std::uint32_t c = state_[2];
  std::uint32_t d = state_[3];
  std::uint32_t e = state_[4];
  std::uint32_t f = state_[5];
  std::uint32_t g = state_[6];
  std::uint32_t h = state_[7];

  for (std::size_t i = 0; i < words.size(); ++i) {
    const std::uint32_t s1 = rotate_right(e, 6u) ^ rotate_right(e, 11u) ^ rotate_right(e, 25u);
    const std::uint32_t choice = (e & f) ^ (~e & g);
    const std::uint32_t temp1 = h + s1 + choice + kRoundConstants[i] + words[i];
    const std::uint32_t s0 = rotate_right(a, 2u) ^ rotate_right(a, 13u) ^ rotate_right(a, 22u);
    const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
    const std::uint32_t temp2 = s0 + majority;

    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }

  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}

std::string Sha256::finish_hex() {
  if (finished_) {
    return {};
  }
  finished_ = true;

  std::array<std::uint8_t, 128> final_block{};
  std::memcpy(final_block.data(), buffer_, buffer_size_);
  final_block[buffer_size_] = 0x80u;

  const std::size_t total = buffer_size_ < 56 ? 64 : 128;
  for (std::size_t i = 0; i < 8; ++i) {
    final_block[total - 8 + i] =
        static_cast<std::uint8_t>((bit_count_ >> (56u - i * 8u)) & 0xFFu);
  }

  transform(final_block.data());
  if (total == 128) {
    transform(final_block.data() + 64);
  }

  std::array<std::uint8_t, 32> digest{};
  for (std::size_t i = 0; i < 8; ++i) {
    digest[i * 4] = static_cast<std::uint8_t>((state_[i] >> 24u) & 0xFFu);
    digest[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16u) & 0xFFu);
    digest[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8u) & 0xFFu);
    digest[i * 4 + 3] = static_cast<std::uint8_t>(state_[i] & 0xFFu);
  }
  return to_hex(digest.data(), digest.size());
}

std::string sha256_hex(std::string_view data) {
  Sha256 hash;
  hash.update(data);
  return hash.finish_hex();
}

Result<FileFingerprint> fingerprint_file(const std::filesystem::path& path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    return file_error("file '" + path.string() + "' does not exist or is not a regular file",
                      ec ? ec.message() : "");
  }

  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return file_error("failed to open file '" + path.string() + "'");
  }

  Sha256 hash;
  std::array<char, 64 * 1024> buffer{};
  std::uintmax_t size = 0;
  while (file) {
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const std::streamsize count = file.gcount();
    if (count > 0) {
      hash.update(buffer.data(), static_cast<std::size_t>(count));
      size += static_cast<std::uintmax_t>(count);
    }
  }
  if (!file.eof()) {
    return file_error("failed while reading file '" + path.string() + "'");
  }

  return FileFingerprint{size, hash.finish_hex()};
}

}  // namespace ft::core
