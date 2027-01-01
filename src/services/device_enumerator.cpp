#include "services/device_enumerator.h"

#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "core/error.h"
#include "domain/output_parser.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

std::string codename_from_observation(const domain::Device& device) {
  for (const char* key : {"device", "product"}) {
    const auto found = device.properties.find(key);
    if (found != device.properties.end() && !found->second.empty()) {
      return found->second;
    }
  }
  return {};
}

void remember_adb_codenames(const std::vector<domain::Device>& devices,
                            const std::shared_ptr<FastbootCodenameCache>& cache) {
  if (cache == nullptr) {
    return;
  }
  for (const domain::Device& device : devices) {
    if (device.transport != domain::DeviceTransport::Adb) {
      continue;
    }
    const std::string codename = codename_from_observation(device);
    if (!codename.empty()) {
      cache->remember_adb(device.serial, codename);
    }
  }
}

std::string fastboot_product(const platform::Runner& runner,
                             const domain::ToolPaths& tools, std::string_view serial,
                             const platform::ProcessOptions& options) {
  try {
    if (!domain::is_valid_serial(serial)) {
      return {};
    }
    domain::FastbootCommandBuilder builder(tools.fastboot);
    builder.serial(std::string(serial));
    auto command = builder.getvar("product");
    if (!command.ok()) {
      return {};
    }
    platform::ProcessOptions merged = options;
    merged.merge_stderr = true;
    auto run =
        run_tool(runner, command.value().argv, merged, "fastboot", "--fastboot-path");
    if (!run.ok()) {
      return {};
    }
    auto parsed = domain::parse_getvar(run.value().stdout_text);
    if (!parsed.ok()) {
      return {};
    }
    for (const domain::GetvarEntry& entry : parsed.value().entries) {
      if (entry.key == "product" && !entry.value.empty()) {
        return entry.value;
      }
    }
  } catch (const std::exception&) {
    return {};
  } catch (...) {
    return {};
  }
  return {};
}

void retain_fastboot_products(
    const std::vector<domain::Device>& devices,
    const std::shared_ptr<FastbootCodenameCache>& cache) {
  if (cache == nullptr) {
    return;
  }
  std::vector<std::pair<std::string, std::string>> present;
  for (const domain::Device& device : devices) {
    if (device.transport != domain::DeviceTransport::Fastboot) {
      continue;
    }
    if (device.state != domain::DeviceState::Fastboot &&
        device.state != domain::DeviceState::Fastbootd) {
      continue;
    }
    present.emplace_back(device.serial,
                         device.state == domain::DeviceState::Fastbootd
                             ? "fastbootd"
                             : "fastboot");
  }
  cache->retain_fastboot_products(present);
}

void resolve_fastboot_codenames(DeviceEnumeration& output, const platform::Runner& runner,
                                const domain::ToolPaths& tools,
                                const platform::ProcessOptions& options,
                                const std::shared_ptr<FastbootCodenameCache>& cache) {
  for (domain::Device& device : output.devices) {
    if (device.transport != domain::DeviceTransport::Fastboot) {
      continue;
    }
    if (device.state != domain::DeviceState::Fastboot &&
        device.state != domain::DeviceState::Fastbootd) {
      continue;
    }
    if (!codename_from_observation(device).empty()) {
      continue;
    }
    const std::string mode = device.state == domain::DeviceState::Fastbootd
                                 ? "fastbootd"
                                 : "fastboot";
    if (cache != nullptr) {
      const std::optional<std::string> cached =
          cache->fastboot_product(device.serial, mode);
      if (cached.has_value()) {
        std::string cached_codename = *cached;
        if (cached_codename.empty()) {
          cached_codename = cache->last_adb(device.serial);
        }
        if (!cached_codename.empty()) {
          device.properties["product"] = std::move(cached_codename);
        }
        continue;
      }
    }
    std::string codename = fastboot_product(runner, tools, device.serial, options);
    if (cache != nullptr) {
      cache->remember_fastboot_product(device.serial, mode, codename);
    }
    if (codename.empty() && cache != nullptr) {
      codename = cache->last_adb(device.serial);
    }
    if (!codename.empty()) {
      device.properties["product"] = std::move(codename);
    }
  }
}

core::Result<DeviceEnumeration> observe_adb(const platform::Runner& runner,
                                            const domain::ToolPaths& tools,
                                            const platform::ProcessOptions& options) {
  const domain::AdbCommandBuilder builder(tools.adb);
  const domain::Command command = builder.devices_l();
  auto run = run_tool(runner, command.argv, options, "adb", "--adb-path");
  if (!run.ok()) {
    return run.error();
  }

  DeviceEnumeration output;
  if (run.value().truncated) {
    output.warnings.emplace_back("adb output was truncated; the device list may be incomplete");
  }
  auto parsed = domain::parse_adb_devices(run.value().stdout_text);
  if (!parsed.ok()) {
    auto error = parsed.error();
    replace_with_process_context(error, command.argv, run.value(), options.merge_stderr);
    return error;
  }
  output.devices = std::move(parsed.value().devices);
  output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                         parsed.value().warnings.end());
  return output;
}

core::Result<DeviceEnumeration> observe_fastboot(const platform::Runner& runner,
                                                 const domain::ToolPaths& tools,
                                                 const platform::ProcessOptions& options) {
  const domain::FastbootCommandBuilder builder(tools.fastboot);
  const domain::Command command = builder.devices_l();
  auto run = run_tool(runner, command.argv, options, "fastboot", "--fastboot-path");
  if (!run.ok()) {
    return run.error();
  }

  DeviceEnumeration output;
  if (run.value().truncated) {
    output.warnings.emplace_back(
        "fastboot output was truncated; the device list may be incomplete");
  }
  auto parsed = domain::parse_fastboot_devices(run.value().stdout_text);
  if (!parsed.ok()) {
    auto error = parsed.error();
    replace_with_process_context(error, command.argv, run.value(), options.merge_stderr);
    return error;
  }
  output.devices = std::move(parsed.value().devices);
  output.warnings.insert(output.warnings.end(), parsed.value().warnings.begin(),
                         parsed.value().warnings.end());
  return output;
}

core::Result<DeviceEnumeration> observe_both(const platform::Runner& runner,
                                             const domain::ToolPaths& tools,
                                             const platform::ProcessOptions& options) {
  // Both transports are observed concurrently so a slow/missing tool does not
  // delay the other observation.
  auto adb_future = std::async(std::launch::async, [&runner, tools, options] {
    return observe_adb(runner, tools, options);
  });
  auto fastboot_future = std::async(std::launch::async, [&runner, tools, options] {
    return observe_fastboot(runner, tools, options);
  });

  auto adb_result = adb_future.get();
  auto fastboot_result = fastboot_future.get();

  const bool adb_cancelled =
      !adb_result.ok() && adb_result.error().code == core::ErrorCode::Cancelled;
  const bool fastboot_cancelled =
      !fastboot_result.ok() && fastboot_result.error().code == core::ErrorCode::Cancelled;
  if (adb_cancelled) {
    return adb_result.error();
  }
  if (fastboot_cancelled) {
    return fastboot_result.error();
  }
  if (!adb_result.ok()) {
    return adb_result.error();
  }
  if (!fastboot_result.ok()) {
    return fastboot_result.error();
  }

  DeviceEnumeration output = std::move(adb_result.value());
  std::set<std::string> adb_serials;
  for (const auto& device : output.devices) {
    adb_serials.insert(device.serial);
  }

  DeviceEnumeration fastboot = std::move(fastboot_result.value());
  output.warnings.insert(output.warnings.end(), fastboot.warnings.begin(), fastboot.warnings.end());
  for (auto& device : fastboot.devices) {
    if (adb_serials.count(device.serial) != 0) {
      output.warnings.push_back("serial '" + device.serial +
                                "' is reported by both adb and fastboot");
    }
    output.devices.push_back(std::move(device));
  }
  return output;
}

}  // namespace

void FastbootCodenameCache::remember_adb(std::string serial, std::string codename) {
  if (serial.empty() || codename.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  adb_codenames_[std::move(serial)] = std::move(codename);
}

std::string FastbootCodenameCache::last_adb(const std::string& serial) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto found = adb_codenames_.find(serial);
  return found == adb_codenames_.end() ? std::string() : found->second;
}

void FastbootCodenameCache::remember_fastboot_product(std::string serial,
                                                      std::string mode,
                                                      std::string product) {
  if (serial.empty() || mode.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  fastboot_products_[std::move(serial) + "\n" + std::move(mode)] =
      std::move(product);
}

std::optional<std::string> FastbootCodenameCache::fastboot_product(
    const std::string& serial, const std::string& mode) const {
  if (serial.empty() || mode.empty()) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const auto found = fastboot_products_.find(serial + "\n" + mode);
  if (found == fastboot_products_.end()) {
    return std::nullopt;
  }
  return found->second;
}

void FastbootCodenameCache::retain_fastboot_products(
    const std::vector<std::pair<std::string, std::string>>& present) {
  std::set<std::string> keep;
  for (const auto& [serial, mode] : present) {
    keep.insert(serial + "\n" + mode);
  }
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto iterator = fastboot_products_.begin();
       iterator != fastboot_products_.end();) {
    if (keep.count(iterator->first) == 0) {
      iterator = fastboot_products_.erase(iterator);
    } else {
      ++iterator;
    }
  }
}

void FastbootCodenameCache::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  adb_codenames_.clear();
  fastboot_products_.clear();
}

std::shared_ptr<FastbootCodenameCache> shared_fastboot_codename_cache() {
  static const auto cache = std::make_shared<FastbootCodenameCache>();
  return cache;
}

core::Result<DeviceEnumeration> DeviceObservationHub::run(
    const std::string& key, const Operation& operation) {
  std::shared_ptr<Flight> flight;
  std::shared_ptr<std::promise<core::Result<DeviceEnumeration>>> promise;
  bool owner = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = flights_.find(key);
    if (found != flights_.end()) {
      flight = found->second;
    } else {
      promise =
          std::make_shared<std::promise<core::Result<DeviceEnumeration>>>();
      flight = std::make_shared<Flight>();
      flight->future = promise->get_future().share();
      flights_[key] = flight;
      owner = true;
    }
  }
  if (!owner) {
    return core::Result<DeviceEnumeration>{flight->future.get()};
  }
  core::Result<DeviceEnumeration> result = [&operation]() {
    try {
      return operation();
    } catch (const std::exception& error) {
      return core::Result<DeviceEnumeration>{core::Error{
          core::ErrorCode::Internal, "device observation failed",
          "this is an internal error; report it with the command you ran",
          {std::string("exception: ") + error.what()}}};
    } catch (...) {
      return core::Result<DeviceEnumeration>{core::Error{
          core::ErrorCode::Internal, "device observation failed",
          "this is an internal error; report it with the command you ran",
          {"exception: unknown"}}};
    }
  }();
  promise->set_value(result);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = flights_.find(key);
    if (found != flights_.end() && found->second == flight) {
      flights_.erase(found);
    }
  }
  return result;
}

std::shared_ptr<DeviceObservationHub> shared_device_observation_hub() {
  static const auto hub = std::make_shared<DeviceObservationHub>();
  return hub;
}

DeviceEnumerator::DeviceEnumerator(platform::Runner runner,
                                   std::shared_ptr<FastbootCodenameCache> cache,
                                   std::shared_ptr<DeviceObservationHub> hub)
    : runner_(std::move(runner)),
      cache_(cache != nullptr ? std::move(cache) : shared_fastboot_codename_cache()),
      hub_(hub != nullptr ? std::move(hub) : shared_device_observation_hub()) {}

core::Result<DeviceEnumeration> DeviceEnumerator::enumerate(
    const domain::ToolPaths& tools, const platform::ProcessOptions& options,
    bool resolve_fastboot_codenames_flag) const {
  const auto operation = [this, &tools, &options, resolve_fastboot_codenames_flag]()
      -> core::Result<DeviceEnumeration> {
    try {
      auto observed = observe_both(runner_, tools, options);
      if (!observed.ok()) {
        return observed.error();
      }
      retain_fastboot_products(observed.value().devices, cache_);
      remember_adb_codenames(observed.value().devices, cache_);
      if (resolve_fastboot_codenames_flag) {
        resolve_fastboot_codenames(observed.value(), runner_, tools, options, cache_);
      }
      return observed;
    } catch (const std::exception& error) {
      return core::Error{core::ErrorCode::Internal, "device observation failed",
                         "this is an internal error; report it with the command you ran",
                         {std::string("exception: ") + error.what()}};
    } catch (...) {
      return core::Error{core::ErrorCode::Internal, "device observation failed",
                         "this is an internal error; report it with the command you ran",
                         {"exception: unknown"}};
    }
  };
  // A caller-owned cancel token must not cancel another caller's shared query.
  if (options.cancel != nullptr) {
    return operation();
  }
  std::string key = tools.adb;
  key.push_back('\0');
  key += tools.fastboot;
  key.push_back('\0');
  key += std::to_string(options.timeout.count());
  key.push_back('\0');
  key += std::to_string(options.max_capture_bytes);
  key.push_back('\0');
  key += options.merge_stderr ? '1' : '0';
  key.push_back('\0');
  key += resolve_fastboot_codenames_flag ? '1' : '0';
  key.push_back('\0');
  key += std::to_string(
      reinterpret_cast<std::uintptr_t>(cache_.get()));
  return hub_->run(key, operation);
}

}  // namespace ft::services
