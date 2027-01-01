#include "gui/device_poll_policy.h"

namespace ft::gui {

DevicePollDecision device_poll_policy(bool window_active, bool window_visible,
                                      bool busy, bool blocked) {
  if (!window_visible || busy || blocked) {
    return DevicePollDecision{true, 0};
  }
  return DevicePollDecision{false, window_active ? kDevicePollActiveIntervalMs
                                                  : kDevicePollIdleIntervalMs};
}

}  // namespace ft::gui
