#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "core/text.h"
#include "platform/process.h"

TEST(Text, TailOutputDoesNotStartInsideUtf8Sequence) {
  std::string text = "x";
  for (int i = 0; i < 20; ++i) {
    text += "\xE4\xB8\xAD";
  }
  const std::string tail = ft::core::tail_output(text, 2, 59);
  EXPECT_NE(tail.find("..."), std::string::npos);
  EXPECT_EQ(ft::platform::sanitize_output(tail), tail);
}

TEST(Text, TailOutputKeepsWholeLines) {
  const std::string text = "one\ntwo\nthree\nfour\n";
  EXPECT_EQ(ft::core::tail_output(text, 2, 100), "three\nfour");
}

TEST(Text, FormatArgvQuotesOnlyWhenNeeded) {
  EXPECT_EQ(ft::core::format_argv({"adb", "-s", "SERIAL", "reboot", "bootloader"}),
            "adb -s SERIAL reboot bootloader");
  EXPECT_EQ(ft::core::format_argv({"fastboot", "getvar", "partition-size:boot_a"}),
            "fastboot getvar partition-size:boot_a");
  EXPECT_EQ(ft::core::format_argv({"echo", "hello world"}), "echo 'hello world'");
  EXPECT_EQ(ft::core::format_argv({"echo", "it's"}), "echo 'it'\\''s'");
  EXPECT_EQ(ft::core::format_argv({"echo", ""}), "echo ''");
}
