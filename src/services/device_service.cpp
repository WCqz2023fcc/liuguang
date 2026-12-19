#include "services/device_service.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

#include "core/error.h"

namespace ft::services {
namespace {

constexpr int kMaxConsecutiveObservationFailures = 3;
constexpr std::chrono::milliseconds kMinPollInterval{100};

void append_unique(std::vector<std::string>& target, const std::vector<std::string>& source) {
  for (const auto& warning : source) {
    if (std::find(target.begin(), target.end(), warning) == target.end()) {
      target.push_back(warning);
    }
  }
}

}  // namespace

DeviceService::DeviceService(platform::Runner runner, NowFn now, SleepFn sleep)
    : enumerator_(std::move(runner)), now_(std::move(now)), sleep_(std::move(sleep)) {
  if (!now_) {
    now_ = [] { return std::chrono::steady_clock::now(); };
  }
  if (!sleep_) {
    sleep_ = [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); };
  }
}

core::Result<DeviceEnumeration> DeviceService::enumerate(
    const domain::ToolPaths& tools, const platform::ProcessOptions& process) const {
  return enumerator_.enumerate(tools, process);
}

core::Result<DeviceList> DeviceService::list(const domain::ToolPaths& tools,
                                             const platform::ProcessOptions& process) const {
  auto enumerated = enumerator_.enumerate(tools, process);
  if (!enumerated.ok()) {
    return enumerated.error();
  }

  auto grouped = domain::group_devices(enumerated.value().devices);
  DeviceList result;
  result.devices = std::move(grouped.devices);
  result.warnings = std::move(enumerated.value().warnings);
  append_unique(result.warnings, grouped.warnings);
  return result;
}

core::Result<domain::DeviceGroup> DeviceService::select(
    const std::optional<std::string>& serial, const domain::ToolPaths& tools,
    const platform::ProcessOptions& process) const {
  auto listed = list(tools, process);
  if (!listed.ok()) {
    return listed.error();
  }
  return domain::select_device(listed.value().devices, serial);
}

core::Result<WaitResult> DeviceService::wait_for(const std::string& serial,
                                                 domain::DeviceState target,
                                                 const WaitOptions& options) const {
  return wait_until(
      serial, target,
      [target](const domain::DeviceGroup* device) {
        return device != nullptr && domain::group_matches(*device, target);
      },
      options);
}

core::Result<WaitResult> DeviceService::enter_fastboot(const std::string& serial,
                                                       const WaitOptions& options) const {
  return wait_until(
      serial, domain::DeviceState::Fastboot,
      [](const domain::DeviceGroup* device) {
        return device != nullptr && domain::is_fastboot_only(*device);
      },
      options);
}

core::Result<WaitResult> DeviceService::wait_until(const std::string& serial,
                                                   domain::DeviceState target,
                                                   const DevicePredicate& predicate,
                                                   const WaitOptions& options) const {
  if (options.timeout < std::chrono::milliseconds::zero()) {
    return core::Error{core::ExitCode::Usage, "timeout must not be negative", ""};
  }
  if (options.poll_interval < kMinPollInterval) {
    return core::Error{core::ExitCode::Usage,
                       "poll interval must be at least " +
                           std::to_string(kMinPollInterval.count()) + " ms",
                       ""};
  }

  WaitResult result;
  result.serial = serial;
  result.target = target;

  const bool has_deadline = options.timeout.count() > 0;
  const auto start = now_();
  const auto deadline = start + options.timeout;
  int consecutive_failures = 0;

  for (;;) {
    if (has_deadline && now_() >= deadline) {
      return result;
    }

    platform::ProcessOptions observation_process = options.process;
    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        return result;
      }
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (observation_process.timeout.count() <= 0 ||
          observation_process.timeout > remaining_ms) {
        observation_process.timeout = remaining_ms;
      }
    }

    auto observed = list(options.tools, observation_process);
    ++result.polls;
    if (!observed.ok()) {
      if (observed.error().code == core::ExitCode::Cancelled) {
        return observed.error();
      }
      // A failure caused by the overall deadline is a timeout result, not an
      // observation error, even when it is the fourth consecutive failure.
      if (has_deadline && now_() >= deadline) {
        return result;
      }
      ++consecutive_failures;
      if (consecutive_failures > kMaxConsecutiveObservationFailures) {
        return observed.error();
      }
    } else {
      consecutive_failures = 0;
      result.warnings = std::move(observed.value().warnings);
      result.devices = std::move(observed.value().devices);
      const domain::DeviceGroup* device = domain::find_device(result.devices, serial);
      if (device != nullptr) {
        result.target_device = *device;
      } else {
        result.target_device.reset();
      }
      if (predicate(device)) {
        result.reached = true;
        return result;
      }
    }

    if (has_deadline) {
      const auto remaining = deadline - now_();
      if (remaining <= std::chrono::milliseconds::zero()) {
        return result;
      }
      auto interval = options.poll_interval;
      const auto remaining_ms = std::chrono::ceil<std::chrono::milliseconds>(remaining);
      if (interval > remaining_ms) {
        interval = remaining_ms;
      }
      sleep_(interval);
    } else {
      sleep_(options.poll_interval);
    }
  }
}

}  // namespace ft::services
