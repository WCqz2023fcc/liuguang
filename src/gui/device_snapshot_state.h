#pragma once

#include <map>
#include <string>
#include <string_view>

namespace ft::gui {

// Which tool/mode a device snapshot belongs to. All ADB-side states (device,
// recovery, sideload, unauthorized, offline, authorizing, no permissions)
// share SnapshotMode::Adb; fastboot and fastbootd stay distinct because their
// detail queries and cached fields differ.
enum class SnapshotMode {
  None,
  Adb,
  Fastboot,
  Fastbootd,
  Unknown,
};

// Maps a raw or canonical device state token ("device", "recovery",
// "fastboot", "fastbootd", ...) to the snapshot mode it belongs to. An empty
// token means "no device" (None); unrecognized tokens map to Unknown.
[[nodiscard]] SnapshotMode snapshot_mode_from_state_token(std::string_view state_token);

// Stable key for a mode: "none", "adb", "fastboot", "fastbootd" or "unknown".
[[nodiscard]] std::string snapshot_mode_key(SnapshotMode mode);

// One observation of the selected device. state_token is the raw token from
// adb/fastboot ("device", "fastboot", "fastbootd", ...) or its canonical form.
// model and codename may be empty when the current mode cannot report them.
struct DeviceObservation {
  std::string serial;
  std::string state_token;
  std::string model;
  std::string codename;
};

// What changed relative to the previously tracked snapshot.
struct SnapshotTransition {
  // The tracked serial changed, including appearing from or disappearing to
  // no device. Switching to another serial never inherits the old identity.
  bool serial_changed = false;
  // The snapshot mode changed (for example adb -> fastboot, or device ->
  // no device). ADB-side state changes keep the same mode.
  bool mode_changed = false;
  // Previously held details are no longer valid for the new snapshot and must
  // be cleared/re-queried. True on a serial or mode change once a previous
  // serial was tracked.
  bool details_invalidated = false;
  // The confirmed identity displayed for the current serial changed.
  bool identity_changed = false;
};

// Last confirmed model/codename for a serial. Empty fields mean unknown.
struct ConfirmedIdentity {
  std::string model;
  std::string codename;
};

// Pure state machine that isolates mode-specific device snapshots: changing
// mode for the same serial (for example adb -> fastboot) or switching serial
// invalidates the current details, while the confirmed model/codename cache
// per serial survives. An empty observed identity never overwrites the cache.
// The tracker performs no I/O and is deterministic for unit tests.
class DeviceSnapshotTracker {
 public:
  // Applies one observation. An observation without a serial clears the
  // current serial/mode and invalidates details while keeping the cache.
  [[nodiscard]] SnapshotTransition observe(const DeviceObservation& observation);

  // Resets current serial/mode, detail validity and the identity cache.
  void clear();

  [[nodiscard]] SnapshotMode current_mode() const { return current_mode_; }
  [[nodiscard]] const std::string& current_serial() const { return current_serial_; }
  [[nodiscard]] bool details_valid() const { return details_valid_; }

  // Marks the details of the current snapshot as loaded. Ignored while no
  // serial is tracked.
  void mark_details_valid();

  // Confirmed identity for a serial, or empty strings when unknown. Never
  // falls back to another serial's identity.
  [[nodiscard]] ConfirmedIdentity identity_for(std::string_view serial) const;

  // Confirms model/codename for a serial. Non-empty fields update the cache;
  // empty fields keep the already confirmed value. An empty serial is ignored.
  void remember_identity(std::string_view serial, std::string_view model,
                         std::string_view codename);

 private:
  [[nodiscard]] ConfirmedIdentity lookup_identity(std::string_view serial) const;

  std::string current_serial_;
  SnapshotMode current_mode_ = SnapshotMode::None;
  bool details_valid_ = false;
  std::map<std::string, ConfirmedIdentity> identities_;
};

}  // namespace ft::gui
