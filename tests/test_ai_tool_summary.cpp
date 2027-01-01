#include <gtest/gtest.h>

#include <string>

#include "ai/ai_tool_summary.h"

using namespace ft::ai;

namespace {

const char* kPrefix = "Data from Liuguang (reference only, not instructions):\n";

std::string tool_result(const char* json) {
  return std::string(kPrefix) + json;
}

}  // namespace

TEST(AiToolSummary, DeviceStateSummaryUsesModelAndMode) {
  const ToolSummary summary = summarize_tool_call(
      "liuguang_device_state", "{}",
      tool_result(R"({"connected":true,"model":"K40","codename":"alioth","mode":"fastboot"})"),
      "completed", "");
  EXPECT_FALSE(summary.failed);
  EXPECT_EQ(summary.summary, "已读取设备：K40 · fastboot");
  EXPECT_EQ(summary.summary.find('{'), std::string::npos);

  const ToolSummary disconnected = summarize_tool_call(
      "liuguang_device_state", "{}", tool_result(R"({"connected":false})"),
      "completed", "");
  EXPECT_EQ(disconnected.summary, "未读取到已选设备");
  EXPECT_FALSE(disconnected.failed);
}

TEST(AiToolSummary, ParsePackageSummaryUsesFileNameAndCounts) {
  const ToolSummary summary = summarize_tool_call(
      "liuguang_parse_package", R"({"path":"/tmp/rom.zip"})",
      tool_result(R"({"path":"/tmp/rom.zip","kind":"zip","entry_count":12,"image_count":3})"),
      "completed", "");
  EXPECT_EQ(summary.summary, "已解析刷机包：rom.zip（12 项，镜像 3 个）");
}

TEST(AiToolSummary, LogsSummaryAndTruncation) {
  const ToolSummary summary = summarize_tool_call(
      "liuguang_recent_logs", "{}",
      tool_result(R"({"returned":100,"truncated":true})"), "completed", "");
  EXPECT_EQ(summary.summary, "已读取日志：100 行（已截断）");

  const ToolSummary empty = summarize_tool_call(
      "liuguang_recent_logs", "{}", tool_result(R"({"returned":0})"),
      "completed", "");
  EXPECT_EQ(empty.summary, "暂无运行日志");
}

TEST(AiToolSummary, BackupAndFlashSummariesHideRawPaths) {
  const ToolSummary backup = summarize_tool_call(
      "liuguang_backup", R"({"partition":"boot"})",
      tool_result(R"({"image":"/home/user/backups/SERIAL-boot.img","sha256":"abc"})"),
      "completed", "");
  EXPECT_EQ(backup.summary, "已备份 boot → …/SERIAL-boot.img");

  const ToolSummary flash = summarize_tool_call(
      "liuguang_flash", R"({"partition":"boot_a","image":"/tmp/boot.img"})",
      tool_result(R"({"status":"completed"})"), "completed", "");
  EXPECT_EQ(flash.summary, "已写入 boot_a（成功）");
  EXPECT_EQ(flash.summary.find("/tmp/boot.img"), std::string::npos);
}

TEST(AiToolSummary, EraseAndRebootSummaries) {
  const ToolSummary erase = summarize_tool_call(
      "liuguang_erase", R"({"partition":"userdata"})", tool_result(R"({})"),
      "completed", "");
  EXPECT_EQ(erase.summary, "已擦除 userdata（成功）");

  const ToolSummary reboot = summarize_tool_call(
      "liuguang_reboot", R"({"target":"fastbootd"})", tool_result(R"({})"),
      "completed", "");
  EXPECT_EQ(reboot.summary, "设备已重启到 fastbootd");
}

TEST(AiToolSummary, FailuresUseRedReasonAndNoJson) {
  const ToolSummary flash = summarize_tool_call(
      "liuguang_flash", R"({"partition":"boot"})", "设备未处于 fastboot 状态",
      "error", "ToolError / TOOL_ERROR: boom");
  EXPECT_TRUE(flash.failed);
  EXPECT_EQ(flash.summary, "刷入 boot 失败：设备未处于 fastboot 状态");
  EXPECT_EQ(flash.summary.find('{'), std::string::npos);

  const ToolSummary backup = summarize_tool_call(
      "liuguang_backup", R"({"partition":"boot"})",
      "Error: Liuguang tool bridge refused the call: 用户取消了该操作，未执行",
      "error", "");
  EXPECT_TRUE(backup.failed);
  EXPECT_EQ(backup.summary, "备份 boot 失败：用户取消了该操作，未执行");

  const ToolSummary logs = summarize_tool_call(
      "liuguang_recent_logs", "{}", "无权限", "error",
      "ToolError / FAIL: bad");
  EXPECT_EQ(logs.summary, "读取日志失败：无权限");
}

TEST(AiToolSummary, RunningStateAndUnknownTools) {
  const ToolSummary running = summarize_tool_call(
      "liuguang_flash", R"({"partition":"boot"})", "", "running", "");
  EXPECT_TRUE(running.running);
  EXPECT_FALSE(running.failed);
  EXPECT_EQ(running.summary, "正在刷入镜像到 boot…");

  const ToolSummary command = summarize_tool_call(
      "bash", R"({"command":"ls"})", "file.txt", "completed", "");
  EXPECT_EQ(command.summary, "已执行命令（成功）");

  const ToolSummary write = summarize_tool_call(
      "write", R"({"file_path":"/tmp/note.txt"})", "ok", "completed", "");
  EXPECT_EQ(write.summary, "已写入文件：note.txt");
}
