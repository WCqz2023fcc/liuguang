#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>

#include "ai/ai_device_book.h"
#include "ai/ai_diagnostics.h"
#include "ai/ai_package.h"
#include "ai/ai_redaction.h"
#include "test_ai_util.h"

using namespace ft::ai;

namespace {

Paths test_paths(const ft::test::TempDir& dir) {
  return Paths::for_data_dir(dir.path);
}

const DiagnosticFile* find_file(const std::vector<DiagnosticFile>& files,
                                const std::string& name) {
  for (const DiagnosticFile& file : files) {
    if (file.name == name) {
      return &file;
    }
  }
  return nullptr;
}

bool contains_secret(const std::vector<DiagnosticFile>& files,
                     const std::string& needle) {
  return std::any_of(files.begin(), files.end(), [&](const DiagnosticFile& file) {
    return file.content.find(needle) != std::string::npos;
  });
}

}  // namespace

TEST(AiDiagnostics, BuildsRedactedBundleWithDeviceBookAndLogs) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  ft::test::write_text(paths.api_key_file(), "sk-super-secret-api-key\n");
  ft::test::write_text(paths.device_token_file(), "lgd_super_secret_token\n");
  ft::test::write_text(paths.ai_log_file(),
                       "Authorization: Bearer sk-super-secret-api-key\n"
                       "cookie: session=abc123; other=def456\n"
                       "password=hunter2\n"
                       "token=lgd_super_secret_token\n"
                       "GitHub 已绑定：octocat https://github.com/octocat/repo\n"
                       "serial ff4a1341\n");
  ft::test::write_text(paths.tool_log_file(),
                       "{\"tool\":\"liuguang_device_state\",\"result\":\"{\\\"serial\\\":\\\"ff4a1341\\\",\\\"api_key\\\":\\\"sk-super-secret-api-key\\\"}\"}\n");

  DeviceBookRecord record;
  record.serial = "ff4a1341";
  record.model = "Redmi K40";
  record.codename = "alioth";
  record.action = "flash";
  record.result = "failed";
  record.error = "device error";
  record.file = "/tmp/boot.img";
  record.sha256 = std::string(64, 'a');
  ASSERT_TRUE(append_device_record(paths, record).ok);

  DiagnosticContext context;
  context.app_version = "0.1.0-test";
  context.generated_at = "2026-12-27T00:00:00Z";
  context.trigger = "ai_tool_failure";
  context.failing_tool = "liuguang_flash";
  context.failing_command = "fastboot flash boot /tmp/boot.img";
  context.error = "failed with token lgd_super_secret_token and serial ff4a1341";
  context.device = {{"connected", true},
                    {"serial", "ff4a1341"},
                    {"model", "Redmi K40"},
                    {"mode", "fastboot"}};
  context.packages = nlohmann::json::array({{{"path", "/tmp/rom.zip"},
                                             {"kind", "zip"},
                                             {"image_count", 2}}});
  context.recent_log_lines = {
      "Flash failed for ff4a1341",
      "GitHub token ghp_abcdefghijklmnopqrstuvwxyz123456",
      "cookie: session=abc123",
      "password=hunter2",
  };

  const std::vector<DiagnosticFile> files = build_diagnostic_files(paths, context);
  const DiagnosticFile* report = find_file(files, "report.json");
  const DiagnosticFile* snapshot = find_file(files, "device-snapshot.json");
  const DiagnosticFile* book = find_file(files, "device-book.jsonl");
  const DiagnosticFile* readme = find_file(files, "README.txt");
  const DiagnosticFile* failure = find_file(files, "failure.txt");
  const DiagnosticFile* package_file = find_file(files, "packages.json");
  ASSERT_NE(report, nullptr);
  ASSERT_NE(snapshot, nullptr);
  ASSERT_NE(book, nullptr);
  ASSERT_NE(readme, nullptr);
  ASSERT_NE(failure, nullptr);
  ASSERT_NE(package_file, nullptr);

  const nlohmann::json report_json = nlohmann::json::parse(report->content);
  EXPECT_TRUE(report_json.value("redacted", false));
  EXPECT_EQ(report_json.value("kind", ""), "liuguang-diagnostics");
  EXPECT_EQ(report_json.value("version", 0), 1);
  EXPECT_EQ(report_json["device"]["serial"].get<std::string>(), "ff****41");
  EXPECT_EQ(report_json["device_book_record_count"].get<std::size_t>(), 1U);
  EXPECT_EQ(report_json["files"].size(), files.size());

  EXPECT_NE(readme->content.find("已脱敏"), std::string::npos);
  EXPECT_NE(readme->content.find("默认不会上传"), std::string::npos);
  EXPECT_NE(readme->content.find("设备序列号"), std::string::npos);
  EXPECT_NE(failure->content.find("liuguang_flash"), std::string::npos);
  EXPECT_NE(package_file->content.find("rom.zip"), std::string::npos);

  // No raw secrets or raw serials may survive in any generated file.
  for (const char* secret :
       {"sk-super-secret-api-key", "lgd_super_secret_token", "hunter2",
        "abc123", "octocat", "ghp_abcdefghijklmnopqrstuvwxyz123456",
        "ff4a1341"}) {
    EXPECT_FALSE(contains_secret(files, secret)) << secret;
  }
  EXPECT_TRUE(contains_secret(files, "ff****41"));
  EXPECT_TRUE(contains_secret(files, "***"));
  EXPECT_NE(book->content.find("ff****41"), std::string::npos);
  EXPECT_EQ(book->content.find("ff4a1341"), std::string::npos);
  EXPECT_NE(book->content.find("sha256"), std::string::npos);
}

TEST(AiDiagnostics, WritesZipUnderDiagnosticsDirectory) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  DiagnosticContext context;
  context.trigger = "manual";
  context.device = {{"serial", "SERIAL-123456"}};
  context.recent_log_lines = {"hello", "world"};
  const DiagnosticsResult result = create_diagnostics_zip(paths, context);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_TRUE(std::filesystem::is_regular_file(result.zip_path));
  EXPECT_EQ(result.zip_path.parent_path(), paths.diagnostics_dir());
  EXPECT_NE(result.zip_path.filename().string().find("liuguang-diagnostics-"),
            std::string::npos);
  EXPECT_TRUE(result.redacted);
  EXPECT_FALSE(result.files.empty());
  EXPECT_NE(result.report.find("\"redacted\": true"), std::string::npos);
  EXPECT_EQ(result.report.find("SERIAL-123456"), std::string::npos);
  EXPECT_EQ(ft::test::read_text(result.zip_path).substr(0, 2), "PK");
  const PackageParseResult parsed = parse_flash_package(result.zip_path);
  ASSERT_TRUE(parsed.ok) << parsed.error;
  EXPECT_EQ(parsed.data.value("kind", ""), "zip");
  EXPECT_GE(parsed.data.value("entry_count", 0U), result.files.size());
}

TEST(AiDiagnostics, RedactionCoversCredentialsAndGithub) {
  const std::string text =
      "Authorization: Bearer abcdefgh12345678\n"
      "Cookie: SESSION=secret-cookie\n"
      "Set-Cookie: SESSION=secret-cookie2\n"
      "password=topsecret api_key=sk-123456 github_token=ghp_abcdefghijklmnopqrstuvwxyz\n"
      "https://github.com/octocat/hello\n"
      "GitHub 已绑定：octocat\n";
  const std::string redacted =
      redact_sensitive_text(text, {"exact-secret"});
  EXPECT_EQ(redacted.find("abcdefgh12345678"), std::string::npos);
  EXPECT_EQ(redacted.find("secret-cookie"), std::string::npos);
  EXPECT_EQ(redacted.find("secret-cookie2"), std::string::npos);
  EXPECT_EQ(redacted.find("topsecret"), std::string::npos);
  EXPECT_EQ(redacted.find("sk-123456"), std::string::npos);
  EXPECT_EQ(redacted.find("ghp_abcdefghijklmnopqrstuvwxyz"), std::string::npos);
  EXPECT_EQ(redacted.find("octocat"), std::string::npos);
  EXPECT_NE(redacted.find("***"), std::string::npos);

  const std::string with_serial =
      redact_diagnostics_text("serial ff4a1341 token=exact-secret", {"exact-secret"},
                              {"ff4a1341"});
  EXPECT_EQ(with_serial.find("ff4a1341"), std::string::npos);
  EXPECT_EQ(with_serial.find("exact-secret"), std::string::npos);
  EXPECT_NE(with_serial.find("ff****41"), std::string::npos);
}

TEST(AiDiagnostics, MissingFilesStillProduceABundle) {
  ft::test::TempDir dir;
  const Paths paths = test_paths(dir);
  DiagnosticContext context;
  context.trigger = "manual";
  const auto files = build_diagnostic_files(paths, context);
  const DiagnosticFile* report = find_file(files, "report.json");
  ASSERT_NE(report, nullptr);
  const nlohmann::json report_json = nlohmann::json::parse(report->content);
  EXPECT_EQ(report_json["device_book_record_count"].get<std::size_t>(), 0U);
}
