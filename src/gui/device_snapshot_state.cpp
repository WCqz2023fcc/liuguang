#include "gui/device_snapshot_state.h"

#include <algorithm>
#include <cctype>

namespace ft::gui {
namespace {

std::string normalize_token(std::string_view token) {
  const auto is_space = [](unsigned char character) {
    return std::isspace(character) != 0;
  };
  auto begin = token.begin();
  while (begin != token.end() && is_space(static_cast<unsigned char>(*begin))) {
    ++begin;
  }
  auto end = token.end();
  while (end != begin && is_space(static_cast<unsigned char>(*(end - 1)))) {
    --end;
  }
  std::string normalized(begin, end);
  std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                 [](unsigned char character) {
                   return static_cast<char>(std::tolower(character));
                 });
  return normalized;
}

}  // namespace

SnapshotMode snapshot_mode_from_state_token(std::string_view state_token) {
  const std::string token = normalize_token(state_token);
  if (token.empty()) {
    return SnapshotMode::None;
  }
  if (token == "fastboot" || token == "bootloader") {
    return SnapshotMode::Fastboot;
  }
  if (token == "fastbootd") {
    return SnapshotMode::Fastbootd;
  }
  if (token == "device" || token == "recovery" || token == "sideload" ||
      token == "unauthorized" || token == "offline" || token == "authorizing" ||
      token == "no permissions" || token == "adb") {
    return SnapshotMode::Adb;
  }
  return SnapshotMode::Unknown;
}

std::string snapshot_mode_key(SnapshotMode mode) {
  switch (mode) {
    case SnapshotMode::None:
      return "none";
    case SnapshotMode::Adb:
      return "adb";
    case SnapshotMode::Fastboot:
      return "fastboot";
    case SnapshotMode::Fastbootd:
      return "fastbootd";
    case SnapshotMode::Unknown:
      return "unknown";
  }
  return "unknown";
}

SnapshotTransition DeviceSnapshotTracker::observe(const DeviceObservation& observation) {
  SnapshotTransition transition;

  const std::string previous_serial = current_serial_;
  const SnapshotMode previous_mode = current_mode_;
  const bool had_previous_serial = !previous_serial.empty();
  const ConfirmedIdentity previous_identity =
      had_previous_serial ? lookup_identity(previous_serial) : ConfirmedIdentity{};

  const std::string& new_serial = observation.serial;
  SnapshotMode new_mode = SnapshotMode::None;
  if (!new_serial.empty()) {
    new_mode = snapshot_mode_from_state_token(observation.state_token);
    if (new_mode == SnapshotMode::None) {
      // A device is present but its state token is empty: the mode is unknown
      // rather than "no device".
      new_mode = SnapshotMode::Unknown;
    }
  }

  transition.serial_changed = new_serial != previous_serial;
  transition.mode_changed = new_mode != previous_mode;
  transition.details_invalidated =
      had_previous_serial && (transition.serial_changed || transition.mode_changed);

  // Observation may confirm or refresh identity, but an empty observed field
  // never erases an already confirmed value.
  if (!new_serial.empty() &&
      (!observation.model.empty() || !observation.codename.empty())) {
    ConfirmedIdentity& identity = identities_[new_serial];
    if (!observation.model.empty()) {
      identity.model = observation.model;
    }
    if (!observation.codename.empty()) {
      identity.codename = observation.codename;
    }
  }

  const ConfirmedIdentity new_identity =
      new_serial.empty() ? ConfirmedIdentity{} : lookup_identity(new_serial);
  transition.identity_changed = previous_identity.model != new_identity.model ||
                                previous_identity.codename != new_identity.codename;

  current_serial_ = new_serial;
  current_mode_ = new_mode;
  if (new_serial.empty() || transition.serial_changed || transition.mode_changed) {
    details_valid_ = false;
  }
  return transition;
}

void DeviceSnapshotTracker::clear() {
  current_serial_.clear();
  current_mode_ = SnapshotMode::None;
  details_valid_ = false;
  identities_.clear();
}

void DeviceSnapshotTracker::mark_details_valid() {
  if (!current_serial_.empty()) {
    details_valid_ = true;
  }
}

ConfirmedIdentity DeviceSnapshotTracker::identity_for(std::string_view serial) const {
  return lookup_identity(serial);
}

void DeviceSnapshotTracker::remember_identity(std::string_view serial, std::string_view model,
                                              std::string_view codename) {
  if (serial.empty() || (model.empty() && codename.empty())) {
    return;
  }
  ConfirmedIdentity& identity = identities_[std::string(serial)];
  if (!model.empty()) {
    identity.model = std::string(model);
  }
  if (!codename.empty()) {
    identity.codename = std::string(codename);
  }
}

ConfirmedIdentity DeviceSnapshotTracker::lookup_identity(std::string_view serial) const {
  if (serial.empty()) {
    return {};
  }
  const auto found = identities_.find(std::string(serial));
  if (found == identities_.end()) {
    return {};
  }
  return found->second;
}

}  // namespace ft::gui
