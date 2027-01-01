#include <gtest/gtest.h>

#include <string>
#include <utility>

#include "gui/device_snapshot_state.h"

using namespace ft::gui;

namespace {

DeviceObservation observation(std::string serial, std::string state_token,
                              std::string model = {}, std::string codename = {}) {
  DeviceObservation result;
  result.serial = std::move(serial);
  result.state_token = std::move(state_token);
  result.model = std::move(model);
  result.codename = std::move(codename);
  return result;
}

}  // namespace

TEST(DeviceSnapshot, MapsStateTokensToSnapshotModes) {
  EXPECT_EQ(snapshot_mode_from_state_token(""), SnapshotMode::None);
  EXPECT_EQ(snapshot_mode_from_state_token("   "), SnapshotMode::None);

  for (const char* token : {"device", "recovery", "sideload", "unauthorized", "offline",
                            "authorizing", "no permissions", "adb", "DEVICE"}) {
    EXPECT_EQ(snapshot_mode_from_state_token(token), SnapshotMode::Adb) << token;
  }
  for (const char* token : {"fastboot", "bootloader", " FastBoot "}) {
    EXPECT_EQ(snapshot_mode_from_state_token(token), SnapshotMode::Fastboot) << token;
  }
  EXPECT_EQ(snapshot_mode_from_state_token("fastbootd"), SnapshotMode::Fastbootd);
  EXPECT_EQ(snapshot_mode_from_state_token("fastbootd "), SnapshotMode::Fastbootd);
  for (const char* token : {"host", "unknown", "weird"}) {
    EXPECT_EQ(snapshot_mode_from_state_token(token), SnapshotMode::Unknown) << token;
  }
}

TEST(DeviceSnapshot, ModeKeysAreStable) {
  EXPECT_EQ(snapshot_mode_key(SnapshotMode::None), "none");
  EXPECT_EQ(snapshot_mode_key(SnapshotMode::Adb), "adb");
  EXPECT_EQ(snapshot_mode_key(SnapshotMode::Fastboot), "fastboot");
  EXPECT_EQ(snapshot_mode_key(SnapshotMode::Fastbootd), "fastbootd");
  EXPECT_EQ(snapshot_mode_key(SnapshotMode::Unknown), "unknown");
}

TEST(DeviceSnapshot, TrackerStartsEmpty) {
  const DeviceSnapshotTracker tracker;
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::None);
  EXPECT_TRUE(tracker.current_serial().empty());
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_TRUE(tracker.identity_for("SERIAL").model.empty());
  EXPECT_TRUE(tracker.identity_for("SERIAL").codename.empty());
  EXPECT_TRUE(tracker.identity_for("").model.empty());
}

TEST(DeviceSnapshot, AdbStatesShareModeAndKeepDetailsValid) {
  DeviceSnapshotTracker tracker;
  const SnapshotTransition first =
      tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));
  EXPECT_TRUE(first.serial_changed);
  EXPECT_TRUE(first.mode_changed);
  EXPECT_FALSE(first.details_invalidated);
  EXPECT_TRUE(first.identity_changed);
  EXPECT_EQ(tracker.current_serial(), "SERIAL");
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Adb);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");

  tracker.mark_details_valid();
  EXPECT_TRUE(tracker.details_valid());

  for (const char* token : {"recovery", "sideload", "unauthorized", "offline",
                            "authorizing"}) {
    const SnapshotTransition transition = tracker.observe(observation("SERIAL", token));
    EXPECT_FALSE(transition.serial_changed) << token;
    EXPECT_FALSE(transition.mode_changed) << token;
    EXPECT_FALSE(transition.details_invalidated) << token;
    EXPECT_FALSE(transition.identity_changed) << token;
    EXPECT_TRUE(tracker.details_valid()) << token;
    EXPECT_EQ(tracker.current_mode(), SnapshotMode::Adb) << token;
    EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40") << token;
    EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth") << token;
  }
}

TEST(DeviceSnapshot, ModeChangeInvalidatesDetailsAndRetainsIdentity) {
  DeviceSnapshotTracker tracker;
  (void)tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));
  tracker.mark_details_valid();
  ASSERT_TRUE(tracker.details_valid());

  const SnapshotTransition to_fastboot = tracker.observe(observation("SERIAL", "fastboot"));
  EXPECT_FALSE(to_fastboot.serial_changed);
  EXPECT_TRUE(to_fastboot.mode_changed);
  EXPECT_TRUE(to_fastboot.details_invalidated);
  EXPECT_FALSE(to_fastboot.identity_changed);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Fastboot);
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");

  tracker.mark_details_valid();
  ASSERT_TRUE(tracker.details_valid());
  const SnapshotTransition to_fastbootd =
      tracker.observe(observation("SERIAL", "fastbootd"));
  EXPECT_FALSE(to_fastbootd.serial_changed);
  EXPECT_TRUE(to_fastbootd.mode_changed);
  EXPECT_TRUE(to_fastbootd.details_invalidated);
  EXPECT_FALSE(to_fastbootd.identity_changed);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Fastbootd);
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");

  tracker.mark_details_valid();
  const SnapshotTransition back_to_adb = tracker.observe(observation("SERIAL", "device"));
  EXPECT_FALSE(back_to_adb.serial_changed);
  EXPECT_TRUE(back_to_adb.mode_changed);
  EXPECT_TRUE(back_to_adb.details_invalidated);
  EXPECT_FALSE(back_to_adb.identity_changed);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Adb);
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");
}

TEST(DeviceSnapshot, EmptyObservationClearsCurrentButKeepsCache) {
  DeviceSnapshotTracker tracker;
  (void)tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));
  tracker.mark_details_valid();

  const SnapshotTransition cleared = tracker.observe(DeviceObservation{});
  EXPECT_TRUE(cleared.serial_changed);
  EXPECT_TRUE(cleared.mode_changed);
  EXPECT_TRUE(cleared.details_invalidated);
  EXPECT_TRUE(cleared.identity_changed);
  EXPECT_TRUE(tracker.current_serial().empty());
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::None);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");

  const SnapshotTransition again = tracker.observe(DeviceObservation{});
  EXPECT_FALSE(again.serial_changed);
  EXPECT_FALSE(again.mode_changed);
  EXPECT_FALSE(again.details_invalidated);
  EXPECT_FALSE(again.identity_changed);
  EXPECT_FALSE(tracker.details_valid());
}

TEST(DeviceSnapshot, SerialChangeInvalidatesDetailsAndDoesNotLeakPriorIdentity) {
  DeviceSnapshotTracker tracker;
  (void)tracker.observe(observation("A", "device", "Redmi K40", "alioth"));
  tracker.mark_details_valid();

  const SnapshotTransition changed = tracker.observe(observation("B", "device"));
  EXPECT_TRUE(changed.serial_changed);
  EXPECT_FALSE(changed.mode_changed);
  EXPECT_TRUE(changed.details_invalidated);
  EXPECT_TRUE(changed.identity_changed);
  EXPECT_EQ(tracker.current_serial(), "B");
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Adb);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_TRUE(tracker.identity_for("B").model.empty());
  EXPECT_TRUE(tracker.identity_for("B").codename.empty());
  EXPECT_TRUE(tracker.identity_for("").model.empty());
  // Per-serial cache survives and never leaks into B.
  EXPECT_EQ(tracker.identity_for("A").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("A").codename, "alioth");

  const SnapshotTransition confirmed_b =
      tracker.observe(observation("B", "device", "Xiaomi 14", "houji"));
  EXPECT_FALSE(confirmed_b.serial_changed);
  EXPECT_FALSE(confirmed_b.details_invalidated);
  EXPECT_TRUE(confirmed_b.identity_changed);
  EXPECT_EQ(tracker.identity_for("B").model, "Xiaomi 14");
  EXPECT_EQ(tracker.identity_for("B").codename, "houji");

  // Switching back restores A's confirmed identity without a fresh lookup and
  // still invalidates B's details.
  tracker.mark_details_valid();
  const SnapshotTransition back = tracker.observe(observation("A", "device"));
  EXPECT_TRUE(back.serial_changed);
  EXPECT_FALSE(back.mode_changed);
  EXPECT_TRUE(back.details_invalidated);
  EXPECT_TRUE(back.identity_changed);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_EQ(tracker.identity_for("A").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("B").model, "Xiaomi 14");
}

TEST(DeviceSnapshot, EmptyObservedIdentityNeverOverwritesConfirmedCache) {
  DeviceSnapshotTracker tracker;
  (void)tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));

  const SnapshotTransition empty = tracker.observe(observation("SERIAL", "device"));
  EXPECT_FALSE(empty.identity_changed);
  EXPECT_FALSE(empty.mode_changed);
  EXPECT_FALSE(empty.details_invalidated);
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "alioth");

  const SnapshotTransition partial =
      tracker.observe(observation("SERIAL", "device", "", "newcodename"));
  EXPECT_TRUE(partial.identity_changed);
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "Redmi K40");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "newcodename");

  tracker.remember_identity("SERIAL", "New Model", "");
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "New Model");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "newcodename");

  tracker.remember_identity("SERIAL", "", "codename2");
  EXPECT_EQ(tracker.identity_for("SERIAL").model, "New Model");
  EXPECT_EQ(tracker.identity_for("SERIAL").codename, "codename2");

  tracker.remember_identity("", "Ignored", "ignored");
  EXPECT_TRUE(tracker.identity_for("").model.empty());
  tracker.remember_identity("OTHER", "", "");
  EXPECT_TRUE(tracker.identity_for("OTHER").model.empty());
  EXPECT_TRUE(tracker.identity_for("OTHER").codename.empty());
}

TEST(DeviceSnapshot, MarkDetailsValidRequiresTrackedSerial) {
  DeviceSnapshotTracker tracker;
  tracker.mark_details_valid();
  EXPECT_FALSE(tracker.details_valid());

  (void)tracker.observe(observation("SERIAL", "fastboot"));
  tracker.mark_details_valid();
  EXPECT_TRUE(tracker.details_valid());

  (void)tracker.observe(DeviceObservation{});
  tracker.mark_details_valid();
  EXPECT_FALSE(tracker.details_valid());
}

TEST(DeviceSnapshot, ClearResetsCurrentDetailsAndCache) {
  DeviceSnapshotTracker tracker;
  (void)tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));
  tracker.mark_details_valid();
  tracker.clear();

  EXPECT_TRUE(tracker.current_serial().empty());
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::None);
  EXPECT_FALSE(tracker.details_valid());
  EXPECT_TRUE(tracker.identity_for("SERIAL").model.empty());
  EXPECT_TRUE(tracker.identity_for("SERIAL").codename.empty());

  const SnapshotTransition again =
      tracker.observe(observation("SERIAL", "device", "Redmi K40", "alioth"));
  EXPECT_TRUE(again.serial_changed);
  EXPECT_TRUE(again.mode_changed);
  EXPECT_FALSE(again.details_invalidated);
  EXPECT_TRUE(again.identity_changed);
}

TEST(DeviceSnapshot, UnknownAndEmptyTokensWithSerialBecomeUnknownMode) {
  DeviceSnapshotTracker tracker;
  const SnapshotTransition weird = tracker.observe(observation("SERIAL", "weird"));
  EXPECT_TRUE(weird.mode_changed);
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Unknown);
  EXPECT_EQ(snapshot_mode_key(tracker.current_mode()), "unknown");

  const SnapshotTransition empty_token = tracker.observe(observation("SERIAL", ""));
  EXPECT_FALSE(empty_token.serial_changed);
  EXPECT_FALSE(empty_token.mode_changed);
  EXPECT_FALSE(empty_token.details_invalidated);
  EXPECT_FALSE(empty_token.identity_changed);
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Unknown);
  EXPECT_FALSE(tracker.details_valid());

  const SnapshotTransition to_fastboot = tracker.observe(observation("SERIAL", "fastboot"));
  EXPECT_TRUE(to_fastboot.mode_changed);
  EXPECT_TRUE(to_fastboot.details_invalidated);
  EXPECT_EQ(tracker.current_mode(), SnapshotMode::Fastboot);
}
