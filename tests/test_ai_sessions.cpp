#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "ai/ai_paths.h"
#include "ai/ai_sessions.h"
#include "test_ai_util.h"

using namespace ft::ai;

TEST(AiSessions, ListsAndLoadsPlainJsonlSession) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  const std::filesystem::path file =
      paths.sessions_dir() / "project" / "session-test" / "session.v4.jsonl";
  const std::string content =
      R"({"type":"session","version":4,"id":"session-test","createdAt":1000,"cwd":"/tmp","isSeeded":false,"delegationDepth":0})"
      "\n"
      R"({"type":"session/end-seed","seq":0,"time":1001,"data":{}})"
      "\n"
      R"({"type":"user/message","seq":1,"time":1002,"data":{"role":"user","source":{"kind":"user"},"content":[{"type":"text","text":"你好"}]},"surfaceOp":"append"})"
      "\n"
      R"({"type":"user/message","seq":2,"time":1003,"data":{"role":"user","source":{"kind":"runtime-context"},"content":[{"type":"text","text":"injected"}]},"surfaceOp":"append"})"
      "\n"
      R"({"type":"assistant/message","seq":3,"time":1004,"data":{"turn":1,"step":1,"message":{"role":"assistant","content":[{"type":"reasoning","text":"hidden"},{"type":"text","text":"回答"}]}},"surfaceOp":"append"})"
      "\n"
      R"({"type":"tool/call","seq":4,"time":1005,"data":{"callId":"c1","name":"liuguang_device_state","arguments":"{}"}})"
      "\n"
      R"({"type":"tool/result","seq":5,"time":1006,"data":{"message":{"role":"tool","toolCallId":"c1","isError":false,"content":[{"type":"text","text":"{\"serial\":\"S\"}"}]}},"surfaceOp":"append"})"
      "\n";
  ft::test::write_text(file, content);

  const std::vector<SessionSummary> sessions = list_sessions(paths);
  ASSERT_EQ(sessions.size(), 1U);
  EXPECT_EQ(sessions[0].id, "session-test");
  EXPECT_EQ(sessions[0].title, "你好");
  EXPECT_EQ(sessions[0].message_count, 3U);
  EXPECT_EQ(sessions[0].created_at_ms, 1000);
  EXPECT_EQ(sessions[0].updated_at_ms, 1006);

  const SessionLoadResult loaded = load_session(paths, "session-test");
  ASSERT_TRUE(loaded.ok) << loaded.error;
  ASSERT_EQ(loaded.messages.size(), 3U);
  EXPECT_EQ(loaded.messages[0].role, ChatRole::User);
  EXPECT_EQ(loaded.messages[0].text, "你好");
  EXPECT_EQ(loaded.messages[1].role, ChatRole::Assistant);
  EXPECT_EQ(loaded.messages[1].text, "回答");
  EXPECT_EQ(loaded.messages[2].role, ChatRole::Tool);
  EXPECT_EQ(loaded.messages[2].tool, "liuguang_device_state");
  EXPECT_EQ(loaded.messages[2].status, "completed");
  EXPECT_NE(loaded.messages[2].result.find("S"), std::string::npos);

  EXPECT_FALSE(load_session(paths, "session-missing").ok);
}

TEST(AiSessions, DeviceContextWrapperIsHiddenFromHistoryBubbles) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  const std::filesystem::path file =
      paths.sessions_dir() / "project" / "session-context" / "session.v4.jsonl";
  const std::string content =
      R"({"type":"session","version":4,"id":"session-context","createdAt":1,"cwd":"/tmp","isSeeded":false,"delegationDepth":0})"
      "\n"
      R"({"type":"user/message","seq":0,"time":2,"data":{"role":"user","source":{"kind":"user"},"content":[{"type":"text","text":"以下是流光宿主提供的“当前设备”上下文块。\n<device_context>\n{}\n</device_context>\n\n用户请求：\n真正的请求"}]}})"
      "\n";
  ft::test::write_text(file, content);
  const SessionLoadResult loaded = load_session(paths, "session-context");
  ASSERT_TRUE(loaded.ok) << loaded.error;
  ASSERT_EQ(loaded.messages.size(), 1U);
  EXPECT_EQ(loaded.messages[0].text, "真正的请求");
}

TEST(AiSessions, CompressedAndMalformedFilesAreIgnored) {
  ft::test::TempDir dir;
  const Paths paths = Paths::for_data_dir(dir.path);
  ft::test::write_text(paths.sessions_dir() / "a" / "session-compressed" /
                           "session.v4.jsonl.zstd",
                       "not plain jsonl");
  ft::test::write_text(paths.sessions_dir() / "b" / "session-bad" /
                           "session.v4.jsonl",
                       "not json");
  EXPECT_TRUE(list_sessions(paths).empty());
}
