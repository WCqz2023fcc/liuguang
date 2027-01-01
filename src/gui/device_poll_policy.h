#pragma once

namespace ft::gui {

inline constexpr int kDevicePollActiveIntervalMs = 1000;
// Visible but inactive windows are "idle": poll every 4 seconds (3-5s).
inline constexpr int kDevicePollIdleIntervalMs = 4000;

struct DevicePollDecision {
  bool paused = false;
  int interval_ms = 0;
};

// Adaptive device polling policy:
// - hidden/minimized windows pause polling;
// - busy operations and recipe replay/confirmation block polling so a write
//   is never interrupted by a device-list query;
// - an active window polls every 1s; a visible but inactive window every 4s.
[[nodiscard]] DevicePollDecision device_poll_policy(bool window_active,
                                                    bool window_visible,
                                                    bool busy, bool blocked);

}  // namespace ft::gui
