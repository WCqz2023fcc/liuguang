#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "ai/ai_device_book.h"
#include "ai/ai_redaction.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

Paths test_paths(const ft::test::TempDir& dir) {
  return Paths::for_data_dir(dir.path);
}

DeviceBookRecord sample_record(const std::string& serial, const std::string& action,
                               const std::string& result) {
  DeviceBookRecord record;
  record.serial = serial;
  record.model = "Redmi K40";
  record.codename = "alioth";
  record.build = "OS1.0.10.0.TKHCNXM";
  record.slot = "b";
  record.action = action;
  record.parameters = {{"partition", "boot"}, {"image", "/tmp/boot.img"}};
  record.result = result;
  record.file = "/tmp/boot.img";
  record.sha256 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  record.note = "test note";
  return record;
}

}  // namespace

TEST(AiDeviceBook, AppendsAndLoadsSuccessAndFailureRecords) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  DeviceBookRecord success = sample_record("ff4a1341", "flash", "success");
  const DeviceBookResult first = append_device_record(paths, success);
  ASSERT_TRUE(first.ok) << first.error;
  EXPECT_FALSE(first.id.empty());

  DeviceBookRecord failure = sample_record("ff4a1341", "backup", "failed");
  failure.error = "fastboot fetch 不支持";
  ASSERT_TRUE(append_device_record(paths, failure).ok);

  std::string error;
  const auto records = load_device_records(paths, &error);
  EXPECT_TRUE(error.empty());
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ(records[0].action, "flash");
  EXPECT_EQ(records[0].result, "success");
  EXPECT_EQ(records[0].serial, "ff4a1341");
  EXPECT_EQ(records[0].parameters.value("partition", ""), "boot");
  EXPECT_EQ(records[0].sha256, success.sha256);
  EXPECT_EQ(records[1].action, "backup");
  EXPECT_EQ(records[1].result, "failed");
  EXPECT_EQ(records[1].error, "fastboot fetch 不支持");
  EXPECT_NE(ft::test::read_text(paths.device_book_file()).find("\"serial\":\"ff4a1341\""),
            std::string::npos);
}

TEST(AiDeviceBook, ShareCardMasksSerialAndShowsFileHash) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  DeviceBookRecord record = sample_record("ff4a1341", "flash", "success");
  record.serial = "ff4a1341";
  const std::string card = device_book_share_card(record);
  EXPECT_NE(card.find("序列号：ff****41"), std::string::npos);
  EXPECT_EQ(card.find("ff4a1341"), std::string::npos);
  EXPECT_NE(card.find("SHA-256：" + record.sha256), std::string::npos);
  EXPECT_NE(card.find("序列号已打码"), std::string::npos);
  EXPECT_EQ(mask_serial("abcd"), "****");
  EXPECT_EQ(mask_serial("123456"), "12****56");
  (void)paths;
}

TEST(AiDeviceBook, ExportImportRoundTripDeduplicates) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  ASSERT_TRUE(append_device_record(paths, sample_record("SERIAL-A", "flash", "success")).ok);
  ASSERT_TRUE(append_device_record(paths, sample_record("SERIAL-B", "erase", "failed")).ok);
  const std::filesystem::path export_path = dir.path / "book-export.json";
  const DeviceBookResult exported = export_device_book(paths, export_path);
  ASSERT_TRUE(exported.ok) << exported.error;
  const std::string text = ft::test::read_text(export_path);
  EXPECT_NE(text.find("\"kind\": \"liuguang-device-book\""), std::string::npos);
  EXPECT_NE(text.find("\"version\": 1"), std::string::npos);
  EXPECT_NE(text.find("SERIAL-B"), std::string::npos);

  const std::filesystem::path filtered_path = dir.path / "serial-a.json";
  ASSERT_TRUE(export_device_book(paths, filtered_path, "SERIAL-A").ok);
  const std::string filtered = ft::test::read_text(filtered_path);
  EXPECT_NE(filtered.find("SERIAL-A"), std::string::npos);
  EXPECT_EQ(filtered.find("SERIAL-B"), std::string::npos);

  const DeviceBookImportResult duplicate = import_device_book(paths, export_path);
  EXPECT_TRUE(duplicate.ok) << duplicate.error;
  EXPECT_EQ(duplicate.imported, 0);
  EXPECT_EQ(duplicate.skipped, 2);
  EXPECT_EQ(load_device_records(paths).size(), 2U);

  // Importing into a fresh data directory preserves records.
  ft::test::TempDir other;
  const DeviceBookImportResult imported =
      import_device_book(test_paths(other), export_path);
  ASSERT_TRUE(imported.ok) << imported.error;
  EXPECT_EQ(imported.imported, 2);
  EXPECT_EQ(load_device_records(test_paths(other)).size(), 2U);
}

TEST(AiDeviceBook, MalformedLinesAreSkippedAndReported) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  ft::test::write_text(
      paths.device_book_file(),
      "not-json\n"
      R"({"time":"2026-01-01T00:00:00Z","serial":"S1","action":"flash","result":"success"})"
      "\n");
  std::string error;
  const auto records = load_device_records(paths, &error);
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].serial, "S1");
  EXPECT_NE(error.find("第 1 行"), std::string::npos);
}

TEST(AiDeviceBook, MissingRequiredFieldsAreRejected) {
  ft::test::TempDir dir;
  DeviceBookRecord record;
  record.action = "flash";
  const DeviceBookResult result = append_device_record(test_paths(dir), record);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(result.error.empty());
}
