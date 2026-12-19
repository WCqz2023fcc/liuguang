#include "services/backup_service.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "core/error.h"
#include "core/sha256.h"
#include "core/text.h"
#include "domain/device.h"
#include "services/tool_runner.h"

namespace ft::services {
namespace {

core::Error io_error(std::string message, std::string hint,
                     std::vector<std::string> context = {}) {
  return core::Error{core::ErrorCode::IoError, std::move(message), std::move(hint),
                     std::move(context)};
}

core::Error parse_error(const std::filesystem::path& manifest, std::string message) {
  return core::Error{core::ErrorCode::ParseError,
                     "invalid backup manifest '" + manifest.string() + "': " + std::move(message),
                     "the manifest is corrupt or was not created by ft", {}};
}

std::optional<core::Error> validate_serial(const std::optional<std::string>& serial) {
  if (!serial || domain::is_valid_serial(*serial)) {
    return std::nullopt;
  }
  return core::Error{core::ErrorCode::Usage,
                     "invalid device serial '" + *serial + "'",
                     "use visible ASCII without whitespace"};
}

bool valid_partition_name(std::string_view partition) {
  if (partition.empty() || partition.front() == '-') {
    return false;
  }
  for (char c : partition) {
    if (core::is_ascii_space(c)) {
      return false;
    }
  }
  return true;
}

bool valid_sha256(std::string_view value) {
  if (value.size() != 64) {
    return false;
  }
  for (char c : value) {
    const bool digit = c >= '0' && c <= '9';
    const bool lower = c >= 'a' && c <= 'f';
    if (!digit && !lower) {
      return false;
    }
  }
  return true;
}

std::optional<std::uintmax_t> parse_uintmax(std::string_view value, int base) {
  if (value.empty()) {
    return std::nullopt;
  }
  std::uintmax_t parsed = 0;
  const auto [ptr, ec] =
      std::from_chars(value.data(), value.data() + value.size(), parsed, base);
  if (ec != std::errc{} || ptr != value.data() + value.size()) {
    return std::nullopt;
  }
  return parsed;
}

std::optional<std::uintmax_t> parse_partition_size(std::string_view value) {
  if (value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
    return parse_uintmax(value.substr(2), 16);
  }
  return parse_uintmax(value, 10);
}

core::Result<BackupManifest> read_manifest(const std::filesystem::path& manifest_path) {
  std::ifstream in(manifest_path, std::ios::binary);
  if (!in) {
    return io_error("cannot read backup manifest '" + manifest_path.string() + "'",
                    "check that the manifest exists and is readable");
  }

  std::string line;
  if (!std::getline(in, line)) {
    return parse_error(manifest_path, "missing format line");
  }
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }
  if (line != "format=ft-backup-v1") {
    return parse_error(manifest_path, "unsupported format");
  }

  BackupManifest manifest;
  bool saw_partition = false;
  bool saw_serial = false;
  bool saw_size = false;
  bool saw_sha256 = false;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    const std::size_t equals = line.find('=');
    if (equals == std::string::npos || equals == 0) {
      return parse_error(manifest_path, "malformed line");
    }
    const std::string key = line.substr(0, equals);
    const std::string value = line.substr(equals + 1);
    if (key == "partition") {
      if (saw_partition) {
        return parse_error(manifest_path, "duplicate partition");
      }
      manifest.partition = value;
      saw_partition = true;
    } else if (key == "serial") {
      if (saw_serial) {
        return parse_error(manifest_path, "duplicate serial");
      }
      manifest.serial = value;
      saw_serial = true;
    } else if (key == "size") {
      if (saw_size) {
        return parse_error(manifest_path, "duplicate size");
      }
      const auto size = parse_uintmax(value, 10);
      if (!size) {
        return parse_error(manifest_path, "invalid size");
      }
      manifest.size = *size;
      saw_size = true;
    } else if (key == "sha256") {
      if (saw_sha256) {
        return parse_error(manifest_path, "duplicate sha256");
      }
      manifest.sha256 = value;
      saw_sha256 = true;
    } else {
      return parse_error(manifest_path, "unknown key '" + key + "'");
    }
  }

  if (!saw_partition || !saw_serial || !saw_size || !saw_sha256) {
    return parse_error(manifest_path, "missing required field");
  }
  if (!valid_partition_name(manifest.partition)) {
    return parse_error(manifest_path, "invalid partition");
  }
  if (!domain::is_valid_serial(manifest.serial)) {
    return parse_error(manifest_path, "invalid serial");
  }
  if (!valid_sha256(manifest.sha256)) {
    return parse_error(manifest_path, "invalid sha256");
  }
  return manifest;
}

core::Result<void> write_manifest(const std::filesystem::path& path,
                                  const BackupManifest& manifest) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    return io_error("cannot write backup manifest '" + path.string() + "'",
                    "check that the output directory is writable");
  }
  out << "format=ft-backup-v1\n";
  out << "partition=" << manifest.partition << "\n";
  out << "serial=" << manifest.serial << "\n";
  out << "size=" << manifest.size << "\n";
  out << "sha256=" << manifest.sha256 << "\n";
  out.flush();
  if (!out) {
    return io_error("failed while writing backup manifest '" + path.string() + "'",
                    "check free disk space and output permissions");
  }
  return {};
}

void remove_file(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

bool context_contains(const core::Error& error, std::string_view needle) {
  for (const auto& entry : error.context) {
    if (std::string_view(entry).find(needle) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

core::Result<std::uintmax_t> get_partition_size(const DeviceService& service,
                                                const std::string& serial,
                                                const std::string& partition,
                                                const domain::ToolPaths& tools,
                                                const platform::ProcessOptions& observe) {
  const std::string variable = "partition-size:" + partition;
  auto result = service.getvar(serial, variable, tools, observe);
  if (!result.ok()) {
    return result.error();
  }
  for (const auto& entry : result.value().entries) {
    if (entry.key != variable) {
      continue;
    }
    const auto size = parse_partition_size(entry.value);
    if (!size) {
      return core::Error{core::ErrorCode::ParseError,
                         "could not parse fastboot size for partition '" + partition +
                             "': '" + entry.value + "'",
                         "check the fastboot output and retry", {}};
    }
    return *size;
  }
  return core::Error{core::ErrorCode::ParseError,
                     "fastboot did not report a size for partition '" + partition + "'",
                     "check the partition name and fastboot support", {}};
}

}  // namespace

std::filesystem::path backup_manifest_path(const std::filesystem::path& image) {
  std::filesystem::path manifest = image;
  manifest += ".ftbackup";
  return manifest;
}

BackupService::BackupService(platform::Runner runner)
    : runner_(std::move(runner)), device_service_(runner_) {}

core::Result<BackupResult> BackupService::backup(
    const BackupRequest& request, const domain::ToolPaths& tools,
    const OperationProcessOptions& processes) const {
  if (const auto invalid = validate_serial(request.serial)) {
    return *invalid;
  }
  if (request.image.empty()) {
    return core::Error{core::ErrorCode::Usage, "backup output path must not be empty",
                       "provide a local output file"};
  }

  const std::filesystem::path manifest_path = backup_manifest_path(request.image);
  std::error_code ec;
  if (std::filesystem::exists(request.image, ec)) {
    return io_error("backup output '" + request.image.string() + "' already exists",
                    "choose a new output path; existing backups are never overwritten");
  }
  if (ec) {
    return io_error("cannot inspect backup output '" + request.image.string() + "': " +
                        ec.message(),
                    "check the output directory permissions");
  }
  if (std::filesystem::exists(manifest_path, ec)) {
    return io_error("backup manifest '" + manifest_path.string() + "' already exists",
                    "choose a new output path; existing backups are never overwritten");
  }
  if (ec) {
    return io_error("cannot inspect backup manifest '" + manifest_path.string() + "': " +
                        ec.message(),
                    "check the output directory permissions");
  }

  domain::FastbootCommandBuilder validation_builder(tools.fastboot);
  auto validation = validation_builder.fetch(request.partition, request.image);
  if (!validation.ok()) {
    return validation.error();
  }

  auto selected = device_service_.select_fastboot(request.serial, tools, processes.observe);
  if (!selected.ok()) {
    return selected.error();
  }

  std::filesystem::path temp_image = request.image;
  temp_image += ".ftpartial";
  std::filesystem::path temp_manifest = manifest_path;
  temp_manifest += ".ftpartial";
  remove_file(temp_image);
  remove_file(temp_manifest);

  domain::FastbootCommandBuilder builder(tools.fastboot);
  builder.serial(selected.value().serial);
  auto command = builder.fetch(request.partition, temp_image);
  if (!command.ok()) {
    return command.error();
  }

  auto run = run_tool(runner_, command.value().argv, processes.execute, "fastboot",
                      "--fastboot-path");
  if (!run.ok()) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    auto error = run.error();
    if (context_contains(error, "does not support fetch")) {
      error.message = "this device does not support fastboot fetch";
      error.hint = "backup via fastboot fetch is unavailable on this bootloader/fastbootd";
    }
    return error;
  }

  if (!std::filesystem::is_regular_file(temp_image, ec)) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return io_error("fastboot fetch did not create '" + temp_image.string() + "'",
                    "check fastboot fetch support and the output directory");
  }

  auto fingerprint = core::fingerprint_file(temp_image);
  if (!fingerprint.ok()) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return fingerprint.error();
  }

  auto expected_size = get_partition_size(device_service_, selected.value().serial,
                                          request.partition, tools, processes.observe);
  if (!expected_size.ok()) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return expected_size.error();
  }
  if (fingerprint.value().size != expected_size.value()) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return io_error(
        "fetched size " + std::to_string(fingerprint.value().size) +
            " for partition '" + request.partition + "' does not match fastboot size " +
            std::to_string(expected_size.value()),
        "retry the backup; if it persists, the partition may have changed during fetch",
        {"image: " + temp_image.string()});
  }

  const BackupManifest manifest{request.partition, selected.value().serial,
                                fingerprint.value().size, fingerprint.value().sha256};
  auto written = write_manifest(temp_manifest, manifest);
  if (!written.ok()) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return written.error();
  }

  if (std::filesystem::exists(request.image, ec) ||
      std::filesystem::exists(manifest_path, ec)) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return io_error("backup output '" + request.image.string() + "' appeared during the fetch",
                    "choose a new output path; existing backups are never overwritten");
  }

  std::filesystem::rename(temp_image, request.image, ec);
  if (ec) {
    remove_file(temp_image);
    remove_file(temp_manifest);
    return io_error("failed to finalize backup image '" + request.image.string() + "': " +
                        ec.message(),
                    "check the output directory permissions");
  }
  std::filesystem::rename(temp_manifest, manifest_path, ec);
  if (ec) {
    remove_file(request.image);
    remove_file(temp_manifest);
    return io_error("failed to finalize backup manifest '" + manifest_path.string() + "': " +
                        ec.message(),
                    "check the output directory permissions");
  }

  BackupResult result;
  result.serial = selected.value().serial;
  result.partition = request.partition;
  result.image = request.image;
  result.manifest = manifest_path;
  result.fingerprint = fingerprint.value();
  return result;
}

core::Result<VerifyResult> BackupService::verify(
    const std::filesystem::path& image) const {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(image, ec)) {
    return io_error("backup image '" + image.string() + "' does not exist or is not a regular file",
                    "check the backup path");
  }
  const std::filesystem::path manifest_path = backup_manifest_path(image);
  if (!std::filesystem::is_regular_file(manifest_path, ec)) {
    return io_error("backup manifest '" + manifest_path.string() + "' does not exist",
                    "keep the .ftbackup file next to the image; recreate the backup if missing");
  }

  auto manifest = read_manifest(manifest_path);
  if (!manifest.ok()) {
    return manifest.error();
  }
  auto fingerprint = core::fingerprint_file(image);
  if (!fingerprint.ok()) {
    return fingerprint.error();
  }
  if (fingerprint.value().size != manifest.value().size ||
      fingerprint.value().sha256 != manifest.value().sha256) {
    return io_error(
        "backup verification failed for '" + image.string() + "'",
        "the image or manifest may be corrupt; recreate the backup",
        {"expected size: " + std::to_string(manifest.value().size),
         "actual size: " + std::to_string(fingerprint.value().size),
         "expected sha256: " + manifest.value().sha256,
         "actual sha256: " + fingerprint.value().sha256});
  }

  VerifyResult result;
  result.image = image;
  result.manifest = manifest_path;
  result.partition = manifest.value().partition;
  result.serial = manifest.value().serial;
  result.fingerprint = fingerprint.value();
  return result;
}

}  // namespace ft::services
