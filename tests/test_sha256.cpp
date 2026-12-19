#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "core/sha256.h"

using ft::core::ErrorCode;

TEST(Sha256, KnownVectors) {
  EXPECT_EQ(ft::core::sha256_hex(""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(ft::core::sha256_hex("abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(ft::core::sha256_hex(
                "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  EXPECT_EQ(ft::core::sha256_hex(std::string(1000000, 'a')),
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(Sha256, IncrementalUpdateMatchesOneShot) {
  const std::string data = "The quick brown fox jumps over the lazy dog";
  ft::core::Sha256 hash;
  hash.update(data.substr(0, 10));
  hash.update(data.substr(10, 17));
  hash.update(data.substr(27));
  EXPECT_EQ(hash.finish_hex(), ft::core::sha256_hex(data));
}

TEST(FileFingerprint, ReadsSizeAndDigest) {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("ft_sha_test_" + std::to_string(::getpid()) + ".bin");
  {
    std::ofstream out(path, std::ios::binary);
    out << "hello file\n";
  }

  auto result = ft::core::fingerprint_file(path);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().size, 11u);
  EXPECT_EQ(result.value().sha256, ft::core::sha256_hex("hello file\n"));

  std::error_code ec;
  std::filesystem::remove(path, ec);
}

TEST(FileFingerprint, MissingFileIsIoError) {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("ft_sha_missing_" + std::to_string(::getpid()) + ".bin");
  auto result = ft::core::fingerprint_file(path);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::IoError);
  EXPECT_NE(result.error().message.find("does not exist"), std::string::npos);
}
