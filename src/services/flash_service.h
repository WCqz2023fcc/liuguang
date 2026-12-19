#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/result.h"
#include "core/sha256.h"
#include "domain/command.h"
#include "domain/device.h"
#include "platform/process.h"
#include "services/device_service.h"
#include "services/operation_process.h"

namespace ft::services {

struct FlashRequest {
  std::optional<std::string> serial;
  std::string partition;
  std::filesystem::path image;
  bool confirmed = false;
  std::string confirmation_token;
};

struct EraseRequest {
  std::optional<std::string> serial;
  std::string partition;
  bool confirmed = false;
  std::string confirmation_token;
};

struct PreparedOperation {
  domain::DeviceGroup device;
  domain::Command command;
  std::optional<core::FileFingerprint> image_fingerprint;
};

// Deterministic confirmation token bound to the operation, target serial,
// partition and image fingerprint. The CLI generates it after confirmation;
// FlashService recomputes it from the selected device and image before writing.
std::string flash_confirmation_token(std::string_view serial, std::string_view partition,
                                     const core::FileFingerprint& fingerprint);
std::string erase_confirmation_token(std::string_view serial, std::string_view partition);

class FlashService {
 public:
  explicit FlashService(platform::Runner runner = platform::run);

  // Read-only preparation used by the CLI to show the target/risk. It selects
  // the fastboot device, validates the image/partition and fingerprints the
  // image, but never runs a write command.
  [[nodiscard]] core::Result<PreparedOperation> prepare_flash(
      const FlashRequest& request, const domain::ToolPaths& tools,
      const platform::ProcessOptions& observe_process) const;
  [[nodiscard]] core::Result<PreparedOperation> prepare_erase(
      const EraseRequest& request, const domain::ToolPaths& tools,
      const platform::ProcessOptions& observe_process) const;

  // Requires confirmed == true and a matching token. The observation process
  // options are used for device selection; the execute options are used for
  // the fastboot flash/erase command.
  [[nodiscard]] core::Result<void> flash(const FlashRequest& request,
                                         const domain::ToolPaths& tools,
                                         const OperationProcessOptions& processes) const;
  [[nodiscard]] core::Result<void> erase(const EraseRequest& request,
                                         const domain::ToolPaths& tools,
                                         const OperationProcessOptions& processes) const;

 private:
  platform::Runner runner_;
  DeviceService device_service_;
};

}  // namespace ft::services
