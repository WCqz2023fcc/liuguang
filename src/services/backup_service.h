#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "core/result.h"
#include "core/sha256.h"
#include "domain/command.h"
#include "platform/process.h"
#include "services/device_service.h"
#include "services/operation_process.h"

namespace ft::services {

struct BackupRequest {
  std::optional<std::string> serial;
  std::string partition;
  std::filesystem::path image;  // output image path
};

struct BackupManifest {
  std::string partition;
  std::string serial;
  std::uintmax_t size = 0;
  std::string sha256;
};

struct BackupResult {
  std::string serial;
  std::string partition;
  std::filesystem::path image;
  std::filesystem::path manifest;
  core::FileFingerprint fingerprint;
};

struct VerifyResult {
  std::filesystem::path image;
  std::filesystem::path manifest;
  std::string partition;
  std::string serial;
  core::FileFingerprint fingerprint;
};

// Raw image path -> sidecar manifest path. For foo.img this is
// foo.img.ftbackup.
std::filesystem::path backup_manifest_path(const std::filesystem::path& image);

class BackupService {
 public:
  explicit BackupService(platform::Runner runner = platform::run);

  // Fetches one partition with fastboot, verifies the fetched size against
  // fastboot's partition-size value, and atomically writes the image plus its
  // sha256 manifest. Existing output files are never overwritten.
  [[nodiscard]] core::Result<BackupResult> backup(
      const BackupRequest& request, const domain::ToolPaths& tools,
      const OperationProcessOptions& processes) const;

  // Local-only verification of an image against its sidecar manifest.
  [[nodiscard]] core::Result<VerifyResult> verify(
      const std::filesystem::path& image) const;

 private:
  platform::Runner runner_;
  DeviceService device_service_;
};

}  // namespace ft::services
