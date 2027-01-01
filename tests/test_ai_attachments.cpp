#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "ai/ai_attachments.h"
#include "test_ai_util.h"

using namespace ft::ai;

TEST(AiAttachments, PathIsWithinHandlesRootSiblingAndAncestor) {
  ft::test::TempDir dir;
  const std::filesystem::path root = dir.path / "workspace";
  const std::filesystem::path nested = root / "uploads" / "file.img";
  const std::filesystem::path sibling = dir.path / "other" / "file.img";
  std::filesystem::create_directories(nested.parent_path());
  std::filesystem::create_directories(sibling.parent_path());
  EXPECT_TRUE(path_is_within(root, root));
  EXPECT_TRUE(path_is_within(nested, root));
  EXPECT_FALSE(path_is_within(sibling, root));
  EXPECT_FALSE(path_is_within(root, nested));
  EXPECT_TRUE(path_is_within(root, dir.path));
}

TEST(AiAttachments, CopiesRegularFileAndCreatesParentDirectories) {
  ft::test::TempDir dir;
  const auto source = dir.path / "source.img";
  const auto destination = dir.path / "uploads" / "job" / "source.img";
  ft::test::write_text(source, "image-bytes");

  const AttachmentCopyResult result = copy_attachment(source, destination);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_TRUE(std::filesystem::is_regular_file(destination));
  EXPECT_EQ(ft::test::read_text(destination), "image-bytes");
}

TEST(AiAttachments, CopiesDirectoryTreeRecursively) {
  ft::test::TempDir dir;
  const auto source = dir.path / "package";
  std::filesystem::create_directories(source / "images");
  ft::test::write_text(source / "flash.txt", "commands");
  ft::test::write_text(source / "images" / "boot.img", "boot");
  const auto destination = dir.path / "uploads" / "job" / "package";

  const AttachmentCopyResult result = copy_attachment(source, destination);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_TRUE(std::filesystem::is_directory(destination));
  EXPECT_EQ(ft::test::read_text(destination / "flash.txt"), "commands");
  EXPECT_EQ(ft::test::read_text(destination / "images" / "boot.img"), "boot");
}

TEST(AiAttachments, MissingSourceAndExistingDestinationFail) {
  ft::test::TempDir dir;
  const auto source = dir.path / "source.img";
  const auto destination = dir.path / "target.img";
  EXPECT_FALSE(copy_attachment(source, destination).ok);

  ft::test::write_text(source, "source");
  ft::test::write_text(destination, "existing");
  const AttachmentCopyResult result = copy_attachment(source, destination);
  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("已存在"), std::string::npos);
  EXPECT_EQ(ft::test::read_text(destination), "existing");
}
