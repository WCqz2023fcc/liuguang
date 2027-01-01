#include <gtest/gtest.h>

#include "gui/device_poll_policy.h"

using namespace ft::gui;

TEST(DevicePollPolicy, ActiveWindowPollsEverySecond) {
  const DevicePollDecision decision = device_poll_policy(true, true, false, false);
  EXPECT_FALSE(decision.paused);
  EXPECT_EQ(decision.interval_ms, 1000);
}

TEST(DevicePollPolicy, VisibleIdleWindowUsesThreeToFiveSecondInterval) {
  const DevicePollDecision decision = device_poll_policy(false, true, false, false);
  EXPECT_FALSE(decision.paused);
  EXPECT_GE(decision.interval_ms, 3000);
  EXPECT_LE(decision.interval_ms, 5000);
}

TEST(DevicePollPolicy, HiddenOrMinimizedWindowPauses) {
  EXPECT_TRUE(device_poll_policy(true, false, false, false).paused);
  EXPECT_TRUE(device_poll_policy(false, false, false, false).paused);
}

TEST(DevicePollPolicy, BusyOperationOrRecipeBlockPauses) {
  const DevicePollDecision busy = device_poll_policy(true, true, true, false);
  EXPECT_TRUE(busy.paused);
  EXPECT_EQ(busy.interval_ms, 0);
  const DevicePollDecision blocked = device_poll_policy(true, true, false, true);
  EXPECT_TRUE(blocked.paused);
  EXPECT_EQ(blocked.interval_ms, 0);
}
