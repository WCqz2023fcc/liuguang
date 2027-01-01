#pragma once

#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/result.h"
#include "domain/command.h"
#include "domain/device.h"
#include "platform/process.h"

namespace ft::services {

struct DeviceEnumeration {
  std::vector<domain::Device> devices;
  std::vector<std::string> warnings;
};

// Remembers device codenames per serial. ADB observation stores the last ADB
// codename for fastboot fallback; fastboot `getvar product` results are cached
// per serial and mode so an unchanged device is not queried on every poll.
class FastbootCodenameCache {
 public:
  void remember_adb(std::string serial, std::string codename);
  [[nodiscard]] std::string last_adb(const std::string& serial) const;
  // getvar product lookups, keyed by serial + mode ("fastboot"/"fastbootd").
  // An empty value caches a failed lookup for an unchanged device.
  void remember_fastboot_product(std::string serial, std::string mode,
                                 std::string product);
  [[nodiscard]] std::optional<std::string> fastboot_product(
      const std::string& serial, const std::string& mode) const;
  // Keeps cached fastboot products only for currently observed serial/mode
  // pairs. Failed lookups are cached as an empty string so an unchanged
  // device is not queried on every poll; removal/reconnect retries once.
  void retain_fastboot_products(
      const std::vector<std::pair<std::string, std::string>>& present);
  void clear();

 private:
  mutable std::mutex mutex_;
  std::map<std::string, std::string> adb_codenames_;
  std::map<std::string, std::string> fastboot_products_;
};

// Process-wide cache used by the product's services. Tests can inject their
// own FastbootCodenameCache into DeviceEnumerator instead.
[[nodiscard]] std::shared_ptr<FastbootCodenameCache> shared_fastboot_codename_cache();

// Single-flight coordinator for device enumeration. Concurrent observations
// with the same key (tool paths, process options, resolve flag and cache)
// share one adb/fastboot invocation instead of starting duplicate tools.
class DeviceObservationHub {
 public:
  using Operation =
      std::function<core::Result<DeviceEnumeration>(void)>;

  [[nodiscard]] core::Result<DeviceEnumeration> run(const std::string& key,
                                                    const Operation& operation);

 private:
  struct Flight {
    std::shared_future<core::Result<DeviceEnumeration>> future;
  };

  std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Flight>> flights_;
};

// Process-wide single-flight hub for GUI, backend and AI device queries.
[[nodiscard]] std::shared_ptr<DeviceObservationHub> shared_device_observation_hub();

// Enumerates devices reported by both `adb devices -l` and
// `fastboot devices -l`. The transport is recorded on each Device but entries
// are not merged here; serials seen from both tools are reported as warnings.
class DeviceEnumerator {
 public:
  explicit DeviceEnumerator(platform::Runner runner = platform::run,
                            std::shared_ptr<FastbootCodenameCache> cache = nullptr,
                            std::shared_ptr<DeviceObservationHub> hub = nullptr);

  // Runs adb and fastboot concurrently. A tool failure or parse failure is
  // returned as an error; a cancellation from either transport takes
  // precedence, otherwise adb's error wins if both fail. Runner exceptions are
  // mapped to ErrorCode::Internal. A device list is never fabricated.
  //
  // When resolve_fastboot_codenames is true, fastboot devices without a
  // codename are enriched with `fastboot -s <serial> getvar product`, cached
  // by serial + mode. A failed lookup falls back to the last ADB codename for
  // that serial. Enrichment is best-effort and never turns a successful
  // enumeration into an error.
  [[nodiscard]] core::Result<DeviceEnumeration> enumerate(
      const domain::ToolPaths& tools, const platform::ProcessOptions& options,
      bool resolve_fastboot_codenames = false) const;

 private:
  platform::Runner runner_;
  std::shared_ptr<FastbootCodenameCache> cache_;
  std::shared_ptr<DeviceObservationHub> hub_;
};

}  // namespace ft::services
