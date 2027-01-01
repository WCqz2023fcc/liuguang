#include <gtest/gtest.h>

#include <string>

#include "ai/ai_events.h"

using namespace ft::ai;

TEST(AiEvents, ParsesHeadlessEventKinds) {
  const Event session = parse_event_line(
      R"({"type":"session","sessionId":"session-1","cwd":"/tmp"})");
  EXPECT_EQ(session.kind, EventKind::Session);
  EXPECT_EQ(session.session_id, "session-1");

  const Event text = parse_event_line(R"({"type":"text","text":"hello"})");
  EXPECT_EQ(text.kind, EventKind::Text);
  EXPECT_EQ(text.text, "hello");

  const Event call = parse_event_line(
      R"({"type":"tool_call","callId":"call_1","tool":"liuguang_device_state","input":{}})");
  EXPECT_EQ(call.kind, EventKind::ToolCall);
  EXPECT_EQ(call.call_id, "call_1");
  EXPECT_EQ(call.tool, "liuguang_device_state");
  EXPECT_EQ(call.input, "{}");

  const Event result = parse_event_line(
      R"({"type":"tool_result","callId":"call_1","status":"completed","result":"ok"})");
  EXPECT_EQ(result.kind, EventKind::ToolResult);
  EXPECT_EQ(result.status, "completed");
  EXPECT_EQ(result.result, "ok");

  const Event final_event = parse_event_line(
      R"({"type":"final","sessionId":"session-1","reason":{"kind":"completed"},"text":"done"})");
  EXPECT_EQ(final_event.kind, EventKind::Final);
  EXPECT_EQ(final_event.reason, "completed");
  EXPECT_EQ(final_event.text, "done");

  const Event error = parse_event_line(R"({"type":"error","message":"boom"})");
  EXPECT_EQ(error.kind, EventKind::Error);
  EXPECT_EQ(error.text, "boom");
}

TEST(AiEvents, InvalidAndUnknownLinesAreReported) {
  const Event invalid = parse_event_line("not json");
  EXPECT_EQ(invalid.kind, EventKind::Invalid);
  EXPECT_FALSE(invalid.raw.empty());

  const Event unknown = parse_event_line(R"({"type":"future"})");
  EXPECT_EQ(unknown.kind, EventKind::Unknown);
  EXPECT_EQ(unknown.raw, "future");
}

TEST(AiConversation, ToolCardsUpdateAndFinalIsNotDuplicated) {
  Conversation conversation;
  conversation.add_user("what device?");
  conversation.apply(parse_event_line(
      R"({"type":"session","sessionId":"session-1"})"));
  conversation.apply(parse_event_line(
      R"({"type":"tool_call","callId":"call_1","tool":"liuguang_device_state","input":{}})"));
  ASSERT_EQ(conversation.messages().size(), 2U);
  EXPECT_EQ(conversation.messages()[1].status, "running");

  conversation.apply(parse_event_line(
      R"({"type":"tool_result","callId":"call_1","status":"completed","result":"{\"serial\":\"S\"}"})"));
  ASSERT_EQ(conversation.messages().size(), 2U);
  EXPECT_EQ(conversation.messages()[1].status, "completed");
  EXPECT_EQ(conversation.messages()[1].result, "{\"serial\":\"S\"}");

  conversation.apply(parse_event_line(R"({"type":"text","text":"final"})"));
  conversation.apply(parse_event_line(
      R"({"type":"final","sessionId":"session-1","reason":{"kind":"completed"},"text":"final"})"));
  EXPECT_TRUE(conversation.final_received());
  EXPECT_EQ(conversation.final_reason(), "completed");
  EXPECT_EQ(conversation.messages().back().text, "final");
  EXPECT_EQ(conversation.messages().back().kind, "final");
  EXPECT_EQ(conversation.messages().size(), 3U);
  EXPECT_EQ(conversation.session_id(), "session-1");
}

TEST(AiConversation, BeginRunKeepsTranscriptAndAllowsRepeatedCallIds) {
  Conversation conversation;
  conversation.add_user("first");
  conversation.apply(parse_event_line(
      R"({"type":"tool_call","callId":"call_1","tool":"liuguang_device_state","input":{}})"));
  conversation.apply(parse_event_line(
      R"({"type":"final","reason":{"kind":"completed"},"text":"done"})"));
  ASSERT_TRUE(conversation.final_received());

  conversation.begin_run();
  EXPECT_FALSE(conversation.final_received());
  EXPECT_EQ(conversation.messages().size(), 3U);
  conversation.add_user("second");
  conversation.apply(parse_event_line(
      R"({"type":"tool_call","callId":"call_1","tool":"liuguang_device_state","input":{}})"));
  EXPECT_EQ(conversation.messages().size(), 5U);
  EXPECT_EQ(conversation.messages().back().status, "running");
}

TEST(AiConversation, ToolResultErrorIdentityIsPreserved) {
  Conversation conversation;
  conversation.apply(parse_event_line(
      R"({"type":"tool_call","callId":"c","tool":"t","input":{}})"));
  conversation.apply(parse_event_line(
      R"({"type":"tool_result","callId":"c","status":"error","result":"nope","error":{"name":"ToolError","code":"FAIL","reason":"bad"}})"));
  const ChatMessage& message = conversation.messages().at(0);
  EXPECT_EQ(message.status, "error");
  EXPECT_NE(message.error.find("ToolError"), std::string::npos);
  EXPECT_NE(message.error.find("FAIL"), std::string::npos);
}

TEST(AiConversation, TruncatedFinalReplacesPrefixInsteadOfDuplicating) {
  Conversation conversation;
  conversation.add_user("long answer");
  conversation.apply(parse_event_line(
      R"({"type":"text","text":"## 结果\n\n第一段"})"));
  ASSERT_EQ(conversation.messages().size(), 2U);
  conversation.apply(parse_event_line(
      R"({"type":"final","sessionId":"session-1","reason":{"kind":"completed"},"text":"## 结果\n\n第一段\n\n完整内容"})"));
  ASSERT_EQ(conversation.messages().size(), 2U);
  EXPECT_EQ(conversation.messages().back().kind, "final");
  EXPECT_EQ(conversation.messages().back().text, "## 结果\n\n第一段\n\n完整内容");
  EXPECT_EQ(conversation.final_text(), "## 结果\n\n第一段\n\n完整内容");
}
