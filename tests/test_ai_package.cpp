#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "ai/ai_package.h"
#include "ai/ai_paths.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

void append_u16(std::vector<char>& output, std::uint16_t value) {
  output.push_back(static_cast<char>(value & 0xffU));
  output.push_back(static_cast<char>((value >> 8U) & 0xffU));
}

void append_u32(std::vector<char>& output, std::uint32_t value) {
  output.push_back(static_cast<char>(value & 0xffU));
  output.push_back(static_cast<char>((value >> 8U) & 0xffU));
  output.push_back(static_cast<char>((value >> 16U) & 0xffU));
  output.push_back(static_cast<char>((value >> 24U) & 0xffU));
}

std::vector<char> make_zip(std::string_view name, std::string_view data) {
  std::vector<char> output;
  append_u32(output, 0x04034b50U);
  append_u16(output, 20);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u32(output, 0);
  append_u32(output, static_cast<std::uint32_t>(data.size()));
  append_u32(output, static_cast<std::uint32_t>(data.size()));
  append_u16(output, static_cast<std::uint16_t>(name.size()));
  append_u16(output, 0);
  output.insert(output.end(), name.begin(), name.end());
  output.insert(output.end(), data.begin(), data.end());
  const std::uint32_t directory_offset = static_cast<std::uint32_t>(output.size());

  append_u32(output, 0x02014b50U);
  append_u16(output, 20);
  append_u16(output, 20);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u32(output, 0);
  append_u32(output, static_cast<std::uint32_t>(data.size()));
  append_u32(output, static_cast<std::uint32_t>(data.size()));
  append_u16(output, static_cast<std::uint16_t>(name.size()));
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u32(output, 0);
  append_u32(output, 0);
  output.insert(output.end(), name.begin(), name.end());
  const std::uint32_t directory_size =
      static_cast<std::uint32_t>(output.size()) - directory_offset;

  append_u32(output, 0x06054b50U);
  append_u16(output, 0);
  append_u16(output, 0);
  append_u16(output, 1);
  append_u16(output, 1);
  append_u32(output, directory_size);
  append_u32(output, directory_offset);
  append_u16(output, 0);
  return output;
}

}  // namespace

TEST(AiPackage, DirectoryListingIdentifiesImagesAndScripts) {
  ft::test::TempDir dir;
  const std::filesystem::path package = dir.path / "rom";
  ft::test::write_text(package / "images" / "boot.img", "not-a-real-image");
  ft::test::write_text(package / "flash_all.sh", "#!/bin/sh\n");
  ft::test::write_text(package / "README.txt", "reference data");

  const PackageParseResult result = parse_flash_package(package);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.data.value("kind", ""), "directory");
  EXPECT_EQ(result.data.value("image_count", 0), 1);
  EXPECT_EQ(result.data.value("script_count", 0), 1);
  const std::string dumped = result.data.dump();
  EXPECT_NE(dumped.find("images/boot.img"), std::string::npos);
  EXPECT_NE(dumped.find("flash_all.sh"), std::string::npos);
  EXPECT_NE(dumped.find("不解压"), std::string::npos);
}

TEST(AiPackage, ZipListingUsesCentralDirectoryWithoutExtracting) {
  ft::test::TempDir dir;
  const std::filesystem::path package = dir.path / "rom.zip";
  const std::vector<char> bytes = make_zip("images/boot.img", "payload");
  ft::test::write_text(package, std::string(bytes.begin(), bytes.end()));

  const PackageParseResult result = parse_flash_package(package);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.data.value("kind", ""), "zip");
  ASSERT_EQ(result.data["images"].size(), 1U);
  EXPECT_EQ(result.data["images"][0]["name"].get<std::string>(), "images/boot.img");
  EXPECT_EQ(result.data["images"][0]["size"].get<std::uintmax_t>(), 7U);
  EXPECT_EQ(result.data.value("total_size", 0U), 7U);
}

TEST(AiPackage, MissingAndMalformedPackagesReturnActionableErrors) {
  ft::test::TempDir dir;
  const PackageParseResult missing = parse_flash_package(dir.path / "missing.zip");
  EXPECT_FALSE(missing.ok);
  EXPECT_FALSE(missing.error.empty());

  ft::test::write_text(dir.path / "bad.zip", "not a zip");
  const PackageParseResult bad = parse_flash_package(dir.path / "bad.zip");
  EXPECT_FALSE(bad.ok);
  EXPECT_NE(bad.error.find("ZIP"), std::string::npos);
}
