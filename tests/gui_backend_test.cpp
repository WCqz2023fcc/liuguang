// Backend-level integration tests for the Qt Quick GUI facade.
//
// AppBackend is constructed against a temporary LIUGUANG_DATA_DIR and fake
// adb/fastboot shell scripts that keep their device state in files. The tests
// cover the client-round behaviour:
//   1. direct operations (flash/erase/backup/verify/restore/reboot/mode switch)
//      execute after service preflight without any confirmation dialog, and a
//      flash image that changes between preflight and execution only raises an
//      orange Toast warning while still completing;
//   2. recipe replay resolves files before start (auto-reuse matching files,
//      SHA mismatch is a non-blocking Toast warning, missing files require a
//      replay-only re-selection that never edits the recipe JSON), shows one
//      pre-start confirmation (one click on “确认”, with risk text kept);
//   3. replay follows ADB <-> fastboot transitions by serial and mode, while
//      serial changes and timeouts fail the replay;
//   4. the selected device snapshot is isolated per mode: switching from ADB to
//      fastboot invalidates ADB-only details immediately, shows “读取中” while
//      serial and confirmed model/codename survive, and never leaks the ADB
//      build/Android/slot into the fastboot snapshot.

#include <QCoreApplication>
#include <QEventLoop>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ai/ai_prompt.h"
#include "core/sha256.h"
#include "gui/app_backend.h"

namespace fs = std::filesystem;

using ft::gui::AppBackend;

namespace {

constexpr const char* kSerial = "TESTSERIAL";
constexpr const char* kOtherSerial = "OTHERSERIAL";

constexpr const char* kFakeAdbScript = R"SH(#!/bin/sh
state_dir='@STATE@'
log_file='@LOG@'
printf 'adb %s\n' "$*" >> "$log_file"
while [ $# -gt 0 ]; do
  case "$1" in
    -s) shift 2 ;;
    *) break ;;
  esac
done
cmd="${1:-}"
[ $# -gt 0 ] && shift
rf() { if [ -f "$state_dir/$1" ]; then cat "$state_dir/$1"; fi; }
case "$cmd" in
  devices)
    if [ -f "$state_dir/adb_reboot_pending" ]; then
      pending="$(cat "$state_dir/adb_reboot_pending")"
      p_serial="${pending%% *}"
      p_at="${pending##* }"
      if [ "$(date +%s%N)" -ge "$p_at" ] 2>/dev/null; then
        printf '%s' "$p_serial" > "$state_dir/adb_serial"
        printf 'device' > "$state_dir/adb_state"
        rm -f "$state_dir/adb_reboot_pending"
      fi
    fi
    adb_serial="$(rf adb_serial)"
    adb_state="$(rf adb_state)"; [ -n "$adb_state" ] || adb_state=device
    adb_other="$(rf adb_other)"
    printf 'List of devices attached\n'
    if [ -n "$adb_serial" ]; then
      if [ "$adb_state" = "device" ]; then
        printf '%s\tdevice product:testcodename model:TestPhone device:testcodename\n' "$adb_serial"
      else
        printf '%s\t%s\n' "$adb_serial" "$adb_state"
      fi
    fi
    if [ -n "$adb_other" ]; then
      printf '%s\tdevice product:other model:OtherPhone device:othercodename\n' "$adb_other"
    fi
    ;;
  reboot)
    target="${1:-system}"
    serial_now="$(rf adb_serial)"
    behavior="$(rf adb_reboot_behavior)"
    case "$target" in
      bootloader|fastboot)
        : > "$state_dir/adb_serial"
        delay="$(rf adb_fastboot_delay_ms)"; [ -n "$delay" ] || delay=0
        if [ "$behavior" = "none" ]; then
          : > "$state_dir/fastboot_serial"
          : > "$state_dir/fastboot_other"
        elif [ "$behavior" = "other" ]; then
          : > "$state_dir/fastboot_serial"
          printf '%s' "$(rf other_serial)" > "$state_dir/fastboot_other"
        else
          if [ "$target" = "fastboot" ]; then
            fb_state="fastbootd"
          else
            fb_state="fastboot"
          fi
          if [ "$delay" -gt 0 ] 2>/dev/null; then
            at=$(( $(date +%s%N) + delay * 1000000 ))
            printf '%s %s %s' "$serial_now" "$at" "$fb_state" > "$state_dir/fastboot_reboot_pending"
            : > "$state_dir/fastboot_serial"
          else
            printf '%s' "$serial_now" > "$state_dir/fastboot_serial"
            printf '%s' "$fb_state" > "$state_dir/fastboot_state"
          fi
          : > "$state_dir/fastboot_other"
        fi
        ;;
      system|recovery)
        delay="$(rf adb_return_delay_ms)"; [ -n "$delay" ] || delay=350
        at=$(( $(date +%s%N) + delay * 1000000 ))
        printf '%s %s' "$serial_now" "$at" > "$state_dir/adb_reboot_pending"
        : > "$state_dir/adb_serial"
        ;;
      *)
        ;;
    esac
    ;;
  shell)
    what="${1:-}"
    case "$what" in
      getprop)
        printf '[ro.product.brand]: [TestBrand]\n'
        printf '[ro.product.manufacturer]: [TestMaker]\n'
        printf '[ro.product.model]: [TestPhone]\n'
        printf '[ro.product.device]: [testcodename]\n'
        printf '[ro.build.version.release]: [14]\n'
        printf '[ro.build.version.incremental]: [TEST.1.2.3]\n'
        printf '[ro.build.date]: [Wed Oct 29 11:14:48 UTC 2025]\n'
        printf '[ro.soc.model]: [SM8650]\n'
        printf '[ro.product.cpu.abi]: [arm64-v8a]\n'
        printf '[ro.boot.slot_suffix]: [_a]\n'
        printf '[ro.boot.flash.locked]: [0]\n'
        printf '[ro.secureboot.lockstate]: [unlocked]\n'
        printf '[ro.kernel.version]: [6.1.0]\n'
        ;;
      wm) printf 'Physical size: 1080x2400\n' ;;
      uname) printf '6.1.0-test\n' ;;
      getenforce) printf 'Enforcing\n' ;;
      df)
        printf 'Filesystem       1K-blocks      Used Available Use%% Mounted on\n'
        printf '/dev/block/dm-1       100000     50000     50000  50%% /data\n'
        ;;
      dumpsys)
        printf 'Current Battery Service state:\n  status: 2\n  level: 76\n  scale: 100\n  temperature: 339\n'
        ;;
      cat)
        printf 'MemTotal:       10000 kB\nMemFree:          500 kB\nMemAvailable:    6000 kB\nBuffers:           10 kB\nCached:           100 kB\n'
        ;;
      for)
        printf '0 1000000 2000000\n1 1500000 2000000\n'
        ;;
      *)
        printf 'fake adb: unsupported shell command: %s\n' "$*" >&2
        exit 2
        ;;
    esac
    ;;
  *)
    printf 'fake adb: unsupported arguments: %s\n' "$*" >&2
    exit 2
    ;;
esac
)SH";

constexpr const char* kFakeFastbootScript = R"SH(#!/bin/sh
state_dir='@STATE@'
log_file='@LOG@'
printf 'fastboot %s\n' "$*" >> "$log_file"
while [ $# -gt 0 ]; do
  case "$1" in
    -s) shift 2 ;;
    *) break ;;
  esac
done
cmd="${1:-}"
[ $# -gt 0 ] && shift
rf() { if [ -f "$state_dir/$1" ]; then cat "$state_dir/$1"; fi; }
mutate_image() {
  img="$(rf drift_image)"
  if [ -n "$img" ] && [ -f "$img" ] && [ ! -f "$state_dir/drift_done" ]; then
    printf 'tampered' >> "$img"
    printf '1' > "$state_dir/drift_done"
    : > "$state_dir/drift_image"
  fi
}
maybe_drift() {
  event="$1"
  trigger="$(rf drift_trigger)"; [ -n "$trigger" ] || trigger=devices
  [ "$trigger" = "$event" ] || return 0
  [ -f "$state_dir/drift_done" ] && return 0
  img="$(rf drift_image)"
  [ -n "$img" ] || return 0
  remaining="$(rf drift_remaining)"; [ -n "$remaining" ] || remaining=1
  if [ "$remaining" -gt 1 ] 2>/dev/null; then
    printf '%s' "$((remaining - 1))" > "$state_dir/drift_remaining"
  else
    mutate_image
  fi
}
case "$cmd" in
  devices)
    if [ -f "$state_dir/fastboot_reboot_pending" ]; then
      pending="$(cat "$state_dir/fastboot_reboot_pending")"
      set -- $pending
      p_serial="$1"; p_at="$2"; p_state="$3"
      if [ "$(date +%s%N)" -ge "$p_at" ] 2>/dev/null; then
        printf '%s' "$p_serial" > "$state_dir/fastboot_serial"
        printf '%s' "$p_state" > "$state_dir/fastboot_state"
        rm -f "$state_dir/fastboot_reboot_pending"
      fi
    fi
    maybe_drift devices
    fb_serial="$(rf fastboot_serial)"
    fb_state="$(rf fastboot_state)"; [ -n "$fb_state" ] || fb_state=fastboot
    fb_other="$(rf fastboot_other)"
    if [ -n "$fb_serial" ]; then printf '%s\t%s\n' "$fb_serial" "$fb_state"; fi
    if [ -n "$fb_other" ]; then printf '%s\t%s\n' "$fb_other" "$fb_state"; fi
    ;;
  getvar)
    var="${1:-}"
    maybe_drift getvar
    if [ "$(rf getvar_fail)" = "1" ]; then
      printf 'fastboot: error: failed to read variable %s\n' "$var" >&2
      exit 1
    fi
    delay="$(rf getvar_delay_ms)"
    if [ -n "$delay" ] && [ "$delay" -gt 0 ] 2>/dev/null; then
      sleep "$((delay / 1000)).$((delay % 1000))"
    fi
    case "$var" in
      product) printf '(bootloader) product: testcodename\n' >&2 ;;
      all)
        printf '(bootloader) product: testcodename\n' >&2
        printf '(bootloader) model: TestPhone\n' >&2
        printf '(bootloader) current-slot: b\n' >&2
        printf '(bootloader) slot-count: 2\n' >&2
        printf '(bootloader) build-version: TEST.2.0\n' >&2
        printf '(bootloader) version-os: 15\n' >&2
        printf '(bootloader) unlocked: yes\n' >&2
        printf '(bootloader) serialno: %s\n' "$(rf fastboot_serial)" >&2
        printf '(bootloader) partition-size:boot: 4096\n' >&2
        ;;
      partition-size:*) printf '(bootloader) %s: 4096\n' "$var" >&2 ;;
      current-slot) printf '(bootloader) current-slot: b\n' >&2 ;;
      *) printf '(bootloader) %s: testvalue\n' "$var" >&2 ;;
    esac
    printf 'Finished. Total time: 0.001s\n'
    ;;
  flash)
    partition="${1:-}"; image="${2:-}"
    maybe_drift flash
    if [ "$(rf flash_require_drift)" = "1" ] && [ ! -f "$state_dir/drift_done" ]; then
      printf 'fastboot: error: image %s has not been verified\n' "$image" >&2
      exit 1
    fi
    printf 'Sending %s (%s)...\n' "$partition" "$image"
    printf 'OKAY [  0.010s]\n'
    printf 'Finished. Total time: 0.011s\n'
    ;;
  erase)
    maybe_drift erase
    printf 'Erasing %s...\n' "${1:-}"
    printf 'OKAY [  0.010s]\n'
    printf 'Finished. Total time: 0.011s\n'
    ;;
  fetch)
    partition="${1:-}"; out="${2:-}"
    maybe_drift fetch
    dd if=/dev/zero of="$out" bs=1 count=4096 2>/dev/null
    printf 'Fetching %s...\n' "$partition"
    printf 'OKAY [  0.010s]\n'
    printf 'Finished. Total time: 0.011s\n'
    ;;
  reboot)
    target="${1:-system}"
    serial_now="$(rf fastboot_serial)"
    : > "$state_dir/fastboot_serial"
    case "$target" in
      bootloader)
        at=$(( $(date +%s%N) + 350 * 1000000 ))
        printf '%s %s fastboot\n' "$serial_now" "$at" > "$state_dir/fastboot_reboot_pending"
        ;;
      fastboot)
        at=$(( $(date +%s%N) + 350 * 1000000 ))
        printf '%s %s fastbootd\n' "$serial_now" "$at" > "$state_dir/fastboot_reboot_pending"
        ;;
      *)
        printf '%s' "$serial_now" > "$state_dir/adb_serial"
        printf 'device' > "$state_dir/adb_state"
        ;;
    esac
    printf 'Rebooting...\n'
    ;;
  *)
    printf 'fake fastboot: unsupported arguments: %s\n' "$*" >&2
    exit 2
    ;;
esac
)SH";

std::string replaceAll(std::string text, const std::string& from, const std::string& to) {
  if (from.empty()) {
    return text;
  }
  std::size_t position = 0;
  while ((position = text.find(from, position)) != std::string::npos) {
    text.replace(position, from.size(), to);
    position += to.size();
  }
  return text;
}

void writeFile(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  ASSERT_TRUE(out.is_open()) << "cannot write " << path;
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return {};
  }
  std::string content((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
  return content;
}

std::size_t countOccurrences(const std::string& haystack, const std::string& needle) {
  if (needle.empty()) {
    return 0;
  }
  std::size_t count = 0;
  std::size_t position = 0;
  while ((position = haystack.find(needle, position)) != std::string::npos) {
    ++count;
    position += needle.size();
  }
  return count;
}

void spin(int milliseconds) {
  QEventLoop loop;
  QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
  loop.exec();
}

bool spinUntil(const std::function<bool()>& predicate, int timeout_ms = 15000,
               int slice_ms = 20) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    spin(slice_ms);
  }
  return predicate();
}

class ScopedEnv {
 public:
  ScopedEnv(const char* name, const std::string& value) : name_(name) {
    qputenv(name_, QByteArray::fromStdString(value));
  }
  ~ScopedEnv() { qunsetenv(name_); }
  ScopedEnv(const ScopedEnv&) = delete;
  ScopedEnv& operator=(const ScopedEnv&) = delete;

 private:
  const char* name_;
};

int next_harness_id = 0;

// Owns one temporary data directory, a pair of stateful fake tool scripts and
// an AppBackend connected to them.
class BackendHarness {
 public:
  explicit BackendHarness(const std::string& initial_mode,
                          const std::string& serial = kSerial) : serial_(serial) {
    temp_dir_ = std::make_unique<QTemporaryDir>();
    EXPECT_TRUE(temp_dir_->isValid());
    root_ = fs::path(temp_dir_->path().toStdString());
    state_dir_ = root_ / "state";
    data_dir_ = root_ / "data";
    tools_dir_ = root_ / "tools";
    images_dir_ = root_ / "images";
    backups_dir_ = root_ / "backups";
    config_dir_ = root_ / "config";
    for (const fs::path& dir :
         {state_dir_, data_dir_ / "ai", data_dir_ / "recipes", tools_dir_, images_dir_,
          backups_dir_, config_dir_}) {
      std::error_code ec;
      fs::create_directories(dir, ec);
    }

    setState("adb_state", "device");
    setState("fastboot_state", "fastboot");
    setState("getvar_fail", "0");
    setState("other_serial", kOtherSerial);
    setState("adb_reboot_behavior", "auto");
    if (initial_mode == "adb") {
      setState("adb_serial", serial);
      setState("fastboot_serial", "");
    } else if (initial_mode == "fastboot") {
      setState("adb_serial", "");
      setState("fastboot_serial", serial);
    } else {
      setState("adb_serial", "");
      setState("fastboot_serial", "");
    }
    writeFile(root_ / "calls.log", {});
    writeFakeTools();

    qputenv("LIUGUANG_DATA_DIR", QByteArray::fromStdString(data_dir_.string()));
    ft::services::shared_fastboot_codename_cache()->clear();

    QCoreApplication::setOrganizationName(QStringLiteral("LiuguangTests"));
    QCoreApplication::setApplicationName(
        QStringLiteral("gui-backend-test-%1").arg(++next_harness_id));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QString::fromStdString(config_dir_.string()));

    backend_ = std::make_unique<AppBackend>();
    QObject::connect(backend_.get(), &AppBackend::errorOccurred, backend_.get(),
                     [this](const QVariantMap& error) { errors_.append(error); });
    QObject::connect(backend_.get(), &AppBackend::recipeConfirmationRequested,
                     backend_.get(),
                     [this](const QVariantMap& request) {
                       confirmation_requests_.append(request);
                     });
    QObject::connect(backend_.get(), &AppBackend::recipeConfirmationDismissed,
                     backend_.get(), [this] { ++confirmation_dismissed_; });
  }

  ~BackendHarness() {
    backend_.reset();
    qunsetenv("LIUGUANG_DATA_DIR");
  }

  BackendHarness(const BackendHarness&) = delete;
  BackendHarness& operator=(const BackendHarness&) = delete;

  AppBackend& backend() { return *backend_; }
  const AppBackend& backend() const { return *backend_; }
  const fs::path& root() const { return root_; }
  const fs::path& dataDir() const { return data_dir_; }
  const fs::path& imagesDir() const { return images_dir_; }
  const fs::path& backupsDir() const { return backups_dir_; }

  void start() {
    backend_->start(QString::fromStdString(adbPath().string()),
                    QString::fromStdString(fastbootPath().string()), false, false);
  }

  bool waitInitialLoad(int timeout_ms = 15000) {
    return spinUntil(
        [this] {
          return backend_->initialLoadFinished() && !backend_->busy() &&
                 backend_->deviceCount() > 0;
        },
        timeout_ms);
  }

  bool waitIdle(int timeout_ms = 15000) {
    return spinUntil([this] { return !backend_->busy(); }, timeout_ms);
  }

  bool waitSnapshot(const std::function<bool(const ft::ai::DeviceSnapshot&)>& predicate,
                    int timeout_ms = 15000) {
    return spinUntil(
        [this, &predicate] { return predicate(backend_->currentDeviceSnapshot()); },
        timeout_ms);
  }

  bool waitForLog(const std::string& needle, int timeout_ms = 15000,
                  std::size_t minimum_count = 1) {
    return spinUntil(
        [this, &needle, minimum_count] {
          return countOccurrences(backend_->logText().toStdString(), needle) >=
                 minimum_count;
        },
        timeout_ms);
  }

  bool waitForLogCount(const std::string& needle, std::size_t expected,
                       int timeout_ms = 15000) {
    return spinUntil(
        [this, &needle, expected] {
          return countOccurrences(backend_->logText().toStdString(), needle) >= expected;
        },
        timeout_ms);
  }

  // Waits until one regular device poll has completed, leaving roughly a
  // second of timer quiet. Used before arming flash drift so the poll cannot
  // consume the armed trigger before prepareFlash runs.
  bool waitForDevicePoll(int timeout_ms = 4000) {
    const std::size_t before = countExactCalls("fastboot devices -l");
    if (!spinUntil(
            [this, before] { return countExactCalls("fastboot devices -l") > before; },
            timeout_ms)) {
      return false;
    }
    spin(120);
    return true;
  }

  void setState(const std::string& key, const std::string& value) {
    writeFile(state_dir_ / key, value);
  }

  std::string state(const std::string& key) const { return readFile(state_dir_ / key); }

  bool hasState(const std::string& key) const {
    std::error_code ec;
    return fs::exists(state_dir_ / key, ec);
  }

  void setFastbootMode(const std::string& serial, const std::string& token = "fastboot") {
    setState("adb_serial", "");
    setState("fastboot_serial", serial);
    setState("fastboot_state", token);
  }

  void setAdbMode(const std::string& serial) {
    setState("fastboot_serial", "");
    setState("adb_serial", serial);
    setState("adb_state", "device");
  }

  void armDrift(const std::string& image, const std::string& trigger = "devices",
                int after = 1) {
    setState("drift_image", image);
    setState("drift_trigger", trigger);
    setState("drift_remaining", std::to_string(after));
    std::error_code ec;
    fs::remove(state_dir_ / "drift_done", ec);
  }

  std::string createImage(const std::string& name, const std::string& content) {
    const fs::path path = images_dir_ / name;
    writeFile(path, content);
    return path.string();
  }

  std::string readImage(const std::string& path) const { return readFile(fs::path(path)); }

  std::string writeRecipe(const std::string& id, const nlohmann::json& document) {
    const fs::path path = data_dir_ / "recipes" / (id + ".json");
    const std::string content = document.dump(2) + "\n";
    writeFile(path, content);
    return content;
  }

  std::string readRecipe(const std::string& id) const {
    return readFile(data_dir_ / "recipes" / (id + ".json"));
  }

  std::string callsLog() const { return readFile(root_ / "calls.log"); }

  std::size_t countExactCalls(const std::string& line) const {
    std::size_t count = 0;
    std::string log = callsLog();
    std::size_t start = 0;
    while (start <= log.size()) {
      const std::size_t end = log.find('\n', start);
      const std::string current =
          log.substr(start, end == std::string::npos ? std::string::npos : end - start);
      if (current == line) {
        ++count;
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
    return count;
  }

  std::size_t countCalls(const std::string& needle) const {
    return countOccurrences(callsLog(), needle);
  }

  std::vector<QVariantMap> toasts() const {
    std::vector<QVariantMap> result;
    if (backend_->toasts() == nullptr) {
      return result;
    }
    const QVariantList entries = backend_->toasts()->toasts();
    for (const QVariant& entry : entries) {
      result.push_back(entry.toMap());
    }
    return result;
  }

  std::vector<QVariantMap> warningToasts() const {
    std::vector<QVariantMap> result;
    for (const QVariantMap& toast : toasts()) {
      if (toast.value(QStringLiteral("tone")).toString() == QStringLiteral("warning")) {
        result.push_back(toast);
      }
    }
    return result;
  }

  const QList<QVariantMap>& errors() const { return errors_; }
  const QList<QVariantMap>& confirmationRequests() const {
    return confirmation_requests_;
  }
  int confirmationDismissed() const { return confirmation_dismissed_; }

  // Recipe replay helpers -------------------------------------------------
  bool waitReplaySettled(int timeout_ms = 15000) {
    return spinUntil(
        [this] {
          const QVariantMap replay = backend_->recipeReplay();
          if (backend_->busy()) {
            return false;
          }
          return replay.value(QStringLiteral("prepared")).toBool() ||
                 replay.value(QStringLiteral("finished")).toBool() ||
                 !replay.value(QStringLiteral("error")).toString().isEmpty();
        },
        timeout_ms);
  }

  bool waitReplayConfirming(int timeout_ms = 15000) {
    return spinUntil(
        [this] {
          return backend_->recipeReplay().value(QStringLiteral("confirming")).toBool();
        },
        timeout_ms);
  }

  bool waitReplayFinished(int timeout_ms = 30000) {
    return spinUntil(
        [this] {
          return backend_->recipeReplay().value(QStringLiteral("finished")).toBool() &&
                 !backend_->busy();
        },
        timeout_ms);
  }

  QVariantMap replayState() const { return backend_->recipeReplay(); }

 private:
  fs::path adbPath() const { return tools_dir_ / "adb.sh"; }
  fs::path fastbootPath() const { return tools_dir_ / "fastboot.sh"; }

  void writeFakeTools() {
    const std::string state = state_dir_.string();
    const std::string log = (root_ / "calls.log").string();
    writeFile(adbPath(), replaceAll(replaceAll(kFakeAdbScript, "@STATE@", state),
                                    "@LOG@", log));
    writeFile(fastbootPath(), replaceAll(replaceAll(kFakeFastbootScript, "@STATE@", state),
                                         "@LOG@", log));
    std::error_code ec;
    fs::permissions(adbPath(), fs::perms::owner_all | fs::perms::group_read |
                                   fs::perms::group_exec | fs::perms::others_read |
                                   fs::perms::others_exec,
                    fs::perm_options::replace, ec);
    fs::permissions(fastbootPath(), fs::perms::owner_all | fs::perms::group_read |
                                        fs::perms::group_exec | fs::perms::others_read |
                                        fs::perms::others_exec,
                    fs::perm_options::replace, ec);
  }

  std::unique_ptr<QTemporaryDir> temp_dir_;
  std::unique_ptr<AppBackend> backend_;
  fs::path root_;
  fs::path state_dir_;
  fs::path data_dir_;
  fs::path tools_dir_;
  fs::path images_dir_;
  fs::path backups_dir_;
  fs::path config_dir_;
  std::string serial_;
  QList<QVariantMap> errors_;
  QList<QVariantMap> confirmation_requests_;
  int confirmation_dismissed_ = 0;
};

nlohmann::json flashStep(const std::string& partition, const std::string& image) {
  return nlohmann::json{{"tool", "liuguang_flash"},
                        {"arguments", {{"partition", partition}, {"image", image}}},
                        {"note", ""}};
}

nlohmann::json eraseStep(const std::string& partition) {
  return nlohmann::json{{"tool", "liuguang_erase"},
                        {"arguments", {{"partition", partition}}},
                        {"note", ""}};
}

nlohmann::json backupStep(const std::string& partition) {
  return nlohmann::json{{"tool", "liuguang_backup"},
                        {"arguments", {{"partition", partition}}},
                        {"note", ""}};
}

nlohmann::json rebootStep(const std::string& target) {
  return nlohmann::json{{"tool", "liuguang_reboot"},
                        {"arguments", {{"target", target}}},
                        {"note", ""}};
}

struct AiActionCall {
  bool finished = false;
  bool ok = false;
  QJsonObject result;
  QString error;

  void start(AppBackend& backend, const QString& tool, const QJsonObject& arguments,
             const QJsonObject& context) {
    backend.executeAiAction(tool, arguments, context,
                            [this](bool success, const QJsonObject& value,
                                   const QString& message) {
                              finished = true;
                              ok = success;
                              result = value;
                              error = message;
                            });
  }
};

QJsonObject aiActionContext(BackendHarness& harness,
                            const std::string& mode = "adb") {
  QJsonObject context;
  context.insert(QStringLiteral("serial"), QString::fromLatin1(kSerial));
  context.insert(QStringLiteral("model"), QStringLiteral("TestPhone"));
  context.insert(QStringLiteral("codename"), QStringLiteral("testcodename"));
  context.insert(QStringLiteral("mode"), QString::fromStdString(mode));
  context.insert(QStringLiteral("state"), QStringLiteral("ADB 设备"));
  context.insert(
      QStringLiteral("backups_dir"),
      QString::fromStdString((harness.dataDir() / "ai" / "backups").string()));
  return context;
}

nlohmann::json makeRecipe(const std::string& id, const std::string& name,
                          const std::vector<std::pair<std::string, std::string>>& files,
                          const std::vector<nlohmann::json>& steps,
                          const std::string& model = "TestPhone",
                          const std::string& codename = "testcodename",
                          const std::string& build = "") {
  nlohmann::json document;
  document["version"] = 1;
  document["id"] = id;
  document["name"] = name;
  document["note"] = "gui backend test recipe";
  document["device"] = {{"model", model}, {"codename", codename}, {"build", build}};
  document["files"] = nlohmann::json::array();
  for (const auto& [path, sha] : files) {
    document["files"].push_back({{"path", path}, {"sha256", sha}});
  }
  document["steps"] = steps;
  return document;
}

QVariantMap detailRow(const QVariantList& rows, const std::string& label) {
  const QString wanted = QString::fromStdString(label);
  for (const QVariant& entry : rows) {
    const QVariantMap map = entry.toMap();
    if (map.value(QStringLiteral("label")).toString() == wanted) {
      return map;
    }
  }
  return {};
}

std::string detailValue(const QVariantList& rows, const std::string& label) {
  return detailRow(rows, label).value(QStringLiteral("value")).toString().toStdString();
}

std::string detailTone(const QVariantList& rows, const std::string& label) {
  return detailRow(rows, label).value(QStringLiteral("tone")).toString().toStdString();
}

std::string replayError(const QVariantMap& replay) {
  return replay.value(QStringLiteral("error")).toString().toStdString();
}

std::string replayMessage(const AppBackend& backend) {
  return backend.recipeMessage().toStdString();
}

}  // namespace

// ---------------------------------------------------------------------------
// Requirement 1: direct GUI operations run without confirmation dialogs.
// ---------------------------------------------------------------------------

TEST(DirectOperations, FlashEraseBackupVerifyRestoreAndRebootRunDirectly) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot(
      [](const ft::ai::DeviceSnapshot& snapshot) {
        return snapshot.mode == "fastboot" && snapshot.serial == kSerial &&
               snapshot.build == "TEST.2.0";
      }));

  // Direct flash: no confirmation; the service token is generated internally.
  const std::string image = harness.createImage("boot.img", "direct-boot-image");
  harness.backend().prepareFlash(QStringLiteral("boot"), QString::fromStdString(image));
  ASSERT_TRUE(harness.waitForLog("Flash completed: partition 'boot' on device 'TESTSERIAL'"));
  ASSERT_TRUE(harness.waitIdle());
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot " + image), 1);

  // Direct erase.
  harness.backend().prepareErase(QStringLiteral("cache"));
  ASSERT_TRUE(harness.waitForLog("Erase completed: partition 'cache' on device 'TESTSERIAL'"));
  ASSERT_TRUE(harness.waitIdle());
  EXPECT_EQ(harness.countExactCalls("fastboot -s TESTSERIAL erase cache"), 1);

  // Direct backup, local verify and restore.
  const std::string backup = (harness.backupsDir() / "boot.img").string();
  harness.backend().runBackup(QStringLiteral("boot"), QString::fromStdString(backup));
  ASSERT_TRUE(
      harness.waitForLog("Backup completed: partition 'boot' from device 'TESTSERIAL'"));
  ASSERT_TRUE(harness.waitIdle());
  ASSERT_TRUE(fs::exists(backup));
  ASSERT_TRUE(fs::exists(backup + ".ftbackup"));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL fetch boot "), 1);

  harness.backend().verifyBackup(QString::fromStdString(backup));
  ASSERT_TRUE(harness.waitForLog("Backup is valid: " + backup));
  ASSERT_TRUE(harness.waitIdle());

  harness.backend().prepareRestore(QString::fromStdString(backup));
  ASSERT_TRUE(
      harness.waitForLog("Restore completed: partition 'boot' on device 'TESTSERIAL'"));
  ASSERT_TRUE(harness.waitIdle());
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot " + backup), 1);

  // Quick reboots execute directly too: fastboot device -> system, then the
  // ADB device -> fastbootd.
  harness.backend().quickAction(QStringLiteral("system"));
  ASSERT_TRUE(harness.waitForLog("Reboot completed: device 'TESTSERIAL' to 'system'."));
  ASSERT_TRUE(harness.waitIdle());
  EXPECT_EQ(harness.countExactCalls("fastboot -s TESTSERIAL reboot"), 1);

  harness.backend().quickAction(QStringLiteral("fastbootd"));
  ASSERT_TRUE(harness.waitForLog("Reboot completed: device 'TESTSERIAL' to 'fastbootd'."));
  ASSERT_TRUE(harness.waitIdle());
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot fastboot"), 1);

  // No confirmation signal exists anymore (the old confirmationRequested
  // signal was removed; referencing it would not compile). Nothing may have
  // failed, and no warning toast is expected for plain direct operations.
  EXPECT_TRUE(harness.errors().isEmpty());
  EXPECT_TRUE(harness.warningToasts().empty());
  EXPECT_EQ(harness.confirmationRequests().size(), 0);
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
  EXPECT_EQ(harness.backend().notifications()->title(), QStringLiteral("重启完成"));
}

TEST(DirectOperations, EnterFastbootRunsDirectlyFromAdb) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial &&
           snapshot.build == "TEST.1.2.3";
  }));

  harness.backend().enterFastboot();
  ASSERT_TRUE(harness.waitForLog("Device 'TESTSERIAL' reached 'fastboot'"));
  ASSERT_TRUE(harness.waitIdle());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.serial == kSerial;
  }));

  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 1);
  EXPECT_TRUE(harness.errors().isEmpty());
  EXPECT_TRUE(harness.warningToasts().empty());
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
}

TEST(DirectOperations, FlashShaDriftWarnsThroughToastAndStillCompletes) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.build == "TEST.2.0";
  }));

  const std::string image = harness.createImage("drift-boot.img", "drift-boot-image-v1");
  const std::string original = harness.readImage(image);

  // The fake fastboot changes the image on the next `devices -l` call, i.e.
  // after preflight fingerprinted it and before FlashService re-fingerprints
  // it for execution. The fake flash command itself only succeeds once the
  // image was changed, proving the backend retried with the new SHA-256.
  ASSERT_TRUE(harness.waitForDevicePoll());
  harness.armDrift(image, "devices", 1);
  harness.setState("flash_require_drift", "1");

  harness.backend().prepareFlash(QStringLiteral("boot"), QString::fromStdString(image));
  ASSERT_TRUE(harness.waitForLog("Flash completed: partition 'boot' on device 'TESTSERIAL'"));
  ASSERT_TRUE(harness.waitIdle());

  EXPECT_TRUE(harness.errors().isEmpty());
  EXPECT_EQ(harness.backend().toasts()->count() >= 1, true);
  const std::vector<QVariantMap> warnings = harness.warningToasts();
  ASSERT_FALSE(warnings.empty()) << "expected an orange warning Toast for SHA drift";
  EXPECT_EQ(warnings.back().value(QStringLiteral("tone")).toString(),
            QStringLiteral("warning"));
  const QString toast_text = warnings.back().value(QStringLiteral("title")).toString() +
                             warnings.back().value(QStringLiteral("message")).toString();
  EXPECT_TRUE(toast_text.contains(QStringLiteral("SHA-256"))) << toast_text.toStdString();

  EXPECT_NE(harness.readImage(image), original);
  EXPECT_TRUE(harness.hasState("drift_done"));
  // Exactly one actual write command ran; the first attempt was rejected by
  // the service token because the image fingerprint changed.
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 1);
  EXPECT_EQ(countOccurrences(harness.backend().logText().toStdString(), "Flash completed"),
            1U);
  EXPECT_FALSE(harness.backend().logText().contains(QStringLiteral("Error [")));
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
}

// ---------------------------------------------------------------------------
// Requirement 2: recipe file resolution and one pre-start confirmation.
// ---------------------------------------------------------------------------

TEST(RecipeReplay, PrepareReusesMatchingFilesWithoutTouchingRecipeJson) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "recipe-boot-image");
  const std::string vendor = harness.createImage("vendor.img", "recipe-vendor-image");
  const nlohmann::json document = makeRecipe(
      "recipe-reuse", "复用文件配方",
      {{boot, ft::core::sha256_hex("recipe-boot-image")},
       {vendor, ft::core::sha256_hex("recipe-vendor-image")}},
      {flashStep("boot", boot), flashStep("vendor", vendor)});
  const std::string disk_bytes = harness.writeRecipe("recipe-reuse", document);

  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-reuse"));
  ASSERT_TRUE(harness.waitReplaySettled());
  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("prepared")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("valid")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  EXPECT_TRUE(replay.value(QStringLiteral("warnings")).toList().isEmpty());
  EXPECT_EQ(replay.value(QStringLiteral("stepCount")).toInt(), 2);

  const QVariantList files = replay.value(QStringLiteral("files")).toList();
  ASSERT_EQ(files.size(), 2);
  for (int index = 0; index < 2; ++index) {
    const QVariantMap file = files.at(index).toMap();
    EXPECT_EQ(file.value(QStringLiteral("status")).toString(), QStringLiteral("matched"));
    EXPECT_TRUE(file.value(QStringLiteral("matched")).toBool());
    EXPECT_TRUE(file.value(QStringLiteral("ok")).toBool());
    EXPECT_FALSE(file.value(QStringLiteral("overridden")).toBool());
    EXPECT_EQ(file.value(QStringLiteral("path")).toString().toStdString(),
              index == 0 ? boot : vendor);
    EXPECT_EQ(file.value(QStringLiteral("recipePath")).toString().toStdString(),
              index == 0 ? boot : vendor);
  }
  EXPECT_EQ(harness.readRecipe("recipe-reuse"), disk_bytes);
  EXPECT_TRUE(harness.warningToasts().empty());
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(RecipeReplay, ShaMismatchIsWarningOnlyAndReplayStillExecutes) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "recipe-original-content");
  const nlohmann::json document = makeRecipe(
      "recipe-mismatch", "SHA 不一致配方",
      {{boot, ft::core::sha256_hex("recipe-original-content")}},
      {flashStep("boot", boot)});
  const std::string disk_bytes = harness.writeRecipe("recipe-mismatch", document);
  // Replace the recorded file with different content after writing the recipe.
  harness.createImage("boot.img", "recipe-changed-content");

  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-mismatch"));
  ASSERT_TRUE(harness.waitReplaySettled());
  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("prepared")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("valid")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  const QVariantList warnings = replay.value(QStringLiteral("warnings")).toList();
  EXPECT_FALSE(warnings.isEmpty());

  const QVariantList files = replay.value(QStringLiteral("files")).toList();
  ASSERT_EQ(files.size(), 1);
  const QVariantMap file = files.at(0).toMap();
  EXPECT_EQ(file.value(QStringLiteral("status")).toString(), QStringLiteral("mismatch"));
  EXPECT_TRUE(file.value(QStringLiteral("ok")).toBool());
  EXPECT_FALSE(file.value(QStringLiteral("matched")).toBool());
  EXPECT_FALSE(file.value(QStringLiteral("warning")).toString().isEmpty());

  const std::vector<QVariantMap> toasts = harness.warningToasts();
  ASSERT_FALSE(toasts.empty()) << "expected an orange Toast warning for SHA mismatch";
  EXPECT_EQ(toasts.back().value(QStringLiteral("tone")).toString(),
            QStringLiteral("warning"));
  EXPECT_TRUE(harness.errors().isEmpty());
  EXPECT_EQ(harness.readRecipe("recipe-mismatch"), disk_bytes);

  // A mismatch is non-blocking: the replay still starts and executes.
  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QVariantMap request = harness.confirmationRequests().at(0);
  EXPECT_EQ(request.value(QStringLiteral("riskLevel")).toString(), QStringLiteral("高"));
  const QString request_id = request.value(QStringLiteral("id")).toString();
  ASSERT_FALSE(request_id.isEmpty());
  EXPECT_TRUE(harness.backend().confirmRecipeReplay(request_id));
  ASSERT_TRUE(harness.waitReplayFinished());
  const QVariantMap finished = harness.replayState();
  EXPECT_TRUE(finished.value(QStringLiteral("finished")).toBool());
  EXPECT_FALSE(finished.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(finished.value(QStringLiteral("error")).toString().isEmpty());
  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：刷入 boot"));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 1);
  EXPECT_EQ(harness.confirmationRequests().size(), 1);
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(RecipeReplay, MissingFileBlocksUntilReplayOnlyReselection) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string missing = (harness.imagesDir() / "missing.img").string();
  const std::string expected_content = "reselected-boot-content";
  const nlohmann::json document = makeRecipe(
      "recipe-missing", "缺文件配方",
      {{missing, ft::core::sha256_hex(expected_content)}},
      {flashStep("boot", missing)});
  const std::string disk_bytes = harness.writeRecipe("recipe-missing", document);

  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-missing"));
  ASSERT_TRUE(harness.waitReplaySettled());
  QVariantMap replay = harness.replayState();
  EXPECT_FALSE(replay.value(QStringLiteral("prepared")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("valid")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("error")).toString().isEmpty());
  EXPECT_TRUE(harness.backend().recipeMessageError());
  QVariantList files = replay.value(QStringLiteral("files")).toList();
  ASSERT_EQ(files.size(), 1);
  EXPECT_EQ(files.at(0).toMap().value(QStringLiteral("status")).toString(),
            QStringLiteral("missing"));
  EXPECT_FALSE(files.at(0).toMap().value(QStringLiteral("ok")).toBool());

  // Starting an invalid replay must not emit a confirmation or execute.
  harness.backend().startRecipeReplay();
  spin(120);
  EXPECT_TRUE(harness.confirmationRequests().isEmpty());
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 0);

  // Re-select a file for this replay only; the recipe JSON on disk is untouched.
  const std::string reselected = harness.createImage("reselected.img", expected_content);
  harness.backend().selectRecipeReplayFile(0, QString::fromStdString(reselected));
  ASSERT_TRUE(spinUntil(
      [&harness, &reselected] {
        const QVariantMap state = harness.replayState();
        const QVariantList state_files = state.value(QStringLiteral("files")).toList();
        if (state_files.isEmpty() ||
            !state.value(QStringLiteral("prepared")).toBool() ||
            harness.backend().busy()) {
          return false;
        }
        return state_files.at(0).toMap().value(QStringLiteral("path")).toString().toStdString() ==
               reselected;
      },
      15000));
  replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("prepared")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("valid")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  files = replay.value(QStringLiteral("files")).toList();
  const QVariantMap selected_file = files.at(0).toMap();
  EXPECT_EQ(selected_file.value(QStringLiteral("status")).toString(),
            QStringLiteral("matched"));
  EXPECT_TRUE(selected_file.value(QStringLiteral("overridden")).toBool());
  EXPECT_EQ(selected_file.value(QStringLiteral("path")).toString().toStdString(),
            reselected);
  EXPECT_EQ(selected_file.value(QStringLiteral("recipePath")).toString().toStdString(),
            missing);
  EXPECT_EQ(harness.readRecipe("recipe-missing"), disk_bytes);
  EXPECT_FALSE(harness.backend().recipeMessageError());

  // The re-selected file now drives a successful replay.
  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QVariantMap request = harness.confirmationRequests().at(0);
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(
      request.value(QStringLiteral("id")).toString()));
  ASSERT_TRUE(harness.waitReplayFinished());
  replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：刷入 boot"));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot " + reselected), 1);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot " + missing), 0);
  EXPECT_EQ(harness.readRecipe("recipe-missing"), disk_bytes);
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(RecipeReplay, OneHighRiskConfirmationCoversEveryStep) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "multi-step-boot");
  const nlohmann::json document = makeRecipe(
      "recipe-multi", "多步高风险配方",
      {{boot, ft::core::sha256_hex("multi-step-boot")}},
      {flashStep("boot", boot), eraseStep("cache")});
  harness.writeRecipe("recipe-multi", document);

  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-multi"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QVariantMap request = harness.confirmationRequests().at(0);
  EXPECT_EQ(request.value(QStringLiteral("riskLevel")).toString(), QStringLiteral("高"));
  EXPECT_FALSE(request.value(QStringLiteral("id")).toString().isEmpty());
  EXPECT_EQ(request.value(QStringLiteral("steps")).toList().size(), 2);
  EXPECT_EQ(request.value(QStringLiteral("files")).toList().size(), 1);
  // Starting only asks; nothing runs until the confirmation arrives.
  EXPECT_FALSE(harness.backend().logText().contains(
      QStringLiteral("配方回放步骤完成")));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 0);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL erase cache"), 0);

  const QString request_id = request.value(QStringLiteral("id")).toString();
  EXPECT_TRUE(harness.backend().confirmRecipeReplay(request_id));
  ASSERT_TRUE(harness.waitReplayFinished());
  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  EXPECT_FALSE(replay.value(QStringLiteral("active")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("confirming")).toBool());

  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：刷入 boot"));
  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：擦除 cache"));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 1);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL erase cache"), 1);
  // Still exactly one pre-start confirmation for both high-risk steps.
  EXPECT_EQ(harness.confirmationRequests().size(), 1);
  EXPECT_EQ(harness.confirmationDismissed(), 0);

  const QVariantList steps = replay.value(QStringLiteral("steps")).toList();
  ASSERT_EQ(steps.size(), 2);
  EXPECT_EQ(steps.at(0).toMap().value(QStringLiteral("status")).toString(),
            QStringLiteral("completed"));
  EXPECT_EQ(steps.at(1).toMap().value(QStringLiteral("status")).toString(),
            QStringLiteral("completed"));
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(RecipeReplay, CancellingConfirmationNeverExecutes) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "cancel-boot");
  harness.writeRecipe("recipe-cancel", makeRecipe(
      "recipe-cancel", "取消确认配方", {{boot, ft::core::sha256_hex("cancel-boot")}},
      {flashStep("boot", boot)}));
  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-cancel"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QString request_id = harness.confirmationRequests().at(0)
                                 .value(QStringLiteral("id"))
                                 .toString();
  harness.backend().cancelRecipeReplayConfirmation(request_id);
  ASSERT_TRUE(spinUntil(
      [&harness] {
        const QVariantMap replay = harness.replayState();
        return !replay.value(QStringLiteral("confirming")).toBool() && !harness.backend().busy();
      },
      8000));
  EXPECT_EQ(harness.confirmationDismissed(), 1);
  EXPECT_EQ(harness.confirmationRequests().size(), 1);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 0);
  EXPECT_FALSE(harness.backend().logText().contains(QStringLiteral("配方回放步骤完成")));

  // The prepared recipe can be started again and then confirmed.
  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 2);
  const QString second_id = harness.confirmationRequests().at(1)
                                .value(QStringLiteral("id"))
                                .toString();
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(second_id));
  ASSERT_TRUE(harness.waitReplayFinished());
  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：刷入 boot"));
  EXPECT_FALSE(harness.replayState().value(QStringLiteral("failed")).toBool());
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 1);
}

TEST(RecipeReplay, LowRiskRecipeConfirmsWithOneClick) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename" &&
           snapshot.build == "TEST.1.2.3";
  }));

  harness.writeRecipe("recipe-low", makeRecipe("recipe-low", "低风险重启配方", {},
                                               {rebootStep("system")}));
  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-low"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QVariantMap request = harness.confirmationRequests().at(0);
  EXPECT_EQ(request.value(QStringLiteral("riskLevel")).toString(), QStringLiteral("中"));
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(
      request.value(QStringLiteral("id")).toString()));
  ASSERT_TRUE(harness.waitReplayFinished());
  ASSERT_TRUE(harness.waitForLog("配方回放步骤完成：重启到 system"));
  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());
  EXPECT_EQ(harness.confirmationRequests().size(), 1);
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot"), 1);
  EXPECT_TRUE(harness.errors().isEmpty());
}

// ---------------------------------------------------------------------------
// Requirement 3: replay waits for mode readiness across ADB <-> fastboot.
// ---------------------------------------------------------------------------

TEST(RecipeReplay, ModeSwitchingAcrossAdbAndFastbootSucceeds) {
  ScopedEnv timeout("LIUGUANG_REPLAY_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_REPLAY_POLL_MS", "100");

  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename" &&
           snapshot.build == "TEST.1.2.3";
  }));

  const std::string boot = harness.createImage("boot.img", "switch-boot-image");
  const nlohmann::json document = makeRecipe(
      "recipe-switch", "跨模式配方", {{boot, ft::core::sha256_hex("switch-boot-image")}},
      {flashStep("boot", boot), rebootStep("system"), backupStep("boot"),
       flashStep("boot", boot), rebootStep("bootloader")});
  harness.writeRecipe("recipe-switch", document);

  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-switch"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  ASSERT_EQ(harness.confirmationRequests().size(), 1);
  const QVariantMap request = harness.confirmationRequests().at(0);
  EXPECT_EQ(request.value(QStringLiteral("riskLevel")).toString(), QStringLiteral("高"));
  EXPECT_EQ(request.value(QStringLiteral("steps")).toList().size(), 5);
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(
      request.value(QStringLiteral("id")).toString()));
  ASSERT_TRUE(harness.waitReplayFinished(30000));

  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_FALSE(replay.value(QStringLiteral("failed")).toBool())
      << replayError(replay) << " / " << replayMessage(harness.backend());
  EXPECT_TRUE(replay.value(QStringLiteral("error")).toString().isEmpty());

  // Mode transitions: flash and backup auto-enter fastboot from ADB, the
  // reboot to system returns to ADB, and the final reboot to bootloader runs
  // through fastboot.
  EXPECT_GE(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 2U);
  EXPECT_GE(harness.countExactCalls("fastboot -s TESTSERIAL reboot"), 1U);
  EXPECT_EQ(harness.countExactCalls("fastboot -s TESTSERIAL reboot bootloader"), 1U);
  EXPECT_GE(harness.countCalls("fastboot -s TESTSERIAL fetch boot "), 1U);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 2U);
  EXPECT_GE(harness.countExactCalls("fastboot -s TESTSERIAL flash boot " + boot), 2U);

  EXPECT_TRUE(harness.waitForLogCount("配方回放步骤完成：刷入 boot", 2));
  EXPECT_TRUE(harness.waitForLog("配方回放步骤完成：备份 boot 到 "));
  EXPECT_TRUE(harness.waitForLog("配方回放步骤完成：重启到 system"));
  EXPECT_TRUE(harness.waitForLog("配方回放步骤完成：重启到 bootloader"));
  EXPECT_TRUE(harness.waitForLog("配方回放完成: 配方回放完成，共 5 步"));
  EXPECT_EQ(harness.confirmationRequests().size(), 1);
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(RecipeReplay, SerialChangeFailsFastDuringModeWait) {
  ScopedEnv timeout("LIUGUANG_REPLAY_WAIT_TIMEOUT_MS", "4000");
  ScopedEnv poll("LIUGUANG_REPLAY_POLL_MS", "100");

  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "serial-change-boot");
  harness.writeRecipe("recipe-serial", makeRecipe(
      "recipe-serial", "序列号变化配方",
      {{boot, ft::core::sha256_hex("serial-change-boot")}}, {flashStep("boot", boot)}));
  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-serial"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  // The auto adb -> fastboot switch makes the target vanish while a different
  // serial appears, which must fail immediately (well before the timeout).
  harness.setState("adb_reboot_behavior", "other");
  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  const QString request_id = harness.confirmationRequests().at(0)
                                 .value(QStringLiteral("id"))
                                 .toString();
  const auto confirmed_at = std::chrono::steady_clock::now();
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(request_id));
  ASSERT_TRUE(harness.waitReplayFinished(15000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - confirmed_at)
                           .count();

  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(harness.backend().recipeMessageError());
  const std::string message = replayMessage(harness.backend());
  EXPECT_FALSE(message.empty());
  EXPECT_TRUE(message.find("serial") != std::string::npos ||
              message.find("序列") != std::string::npos)
      << message;
  EXPECT_TRUE(harness.backend().logText().contains(QStringLiteral("Error: 配方回放失败")))
      << harness.backend().logText().toStdString();
  EXPECT_LT(elapsed, 3000) << "serial change should fail before the 4s timeout";
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 0);
  EXPECT_GE(harness.countCalls("adb -s TESTSERIAL reboot bootloader"), 1U);
}

TEST(RecipeReplay, TimeoutFailsDuringModeWait) {
  ScopedEnv timeout("LIUGUANG_REPLAY_WAIT_TIMEOUT_MS", "1500");
  ScopedEnv poll("LIUGUANG_REPLAY_POLL_MS", "100");

  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::string boot = harness.createImage("boot.img", "timeout-boot");
  harness.writeRecipe("recipe-timeout", makeRecipe(
      "recipe-timeout", "等待超时配方",
      {{boot, ft::core::sha256_hex("timeout-boot")}}, {flashStep("boot", boot)}));
  harness.backend().prepareRecipeReplay(QStringLiteral("recipe-timeout"));
  ASSERT_TRUE(harness.waitReplaySettled());
  ASSERT_TRUE(harness.replayState().value(QStringLiteral("prepared")).toBool());

  // The target disappears after `adb reboot bootloader` and never appears in
  // fastboot, so the mode wait has to time out.
  harness.setState("adb_reboot_behavior", "none");
  harness.backend().startRecipeReplay();
  ASSERT_TRUE(harness.waitReplayConfirming());
  const QString request_id = harness.confirmationRequests().at(0)
                                 .value(QStringLiteral("id"))
                                 .toString();
  const auto confirmed_at = std::chrono::steady_clock::now();
  ASSERT_TRUE(harness.backend().confirmRecipeReplay(request_id));
  ASSERT_TRUE(harness.waitReplayFinished(15000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - confirmed_at)
                           .count();

  const QVariantMap replay = harness.replayState();
  EXPECT_TRUE(replay.value(QStringLiteral("finished")).toBool());
  EXPECT_TRUE(replay.value(QStringLiteral("failed")).toBool());
  EXPECT_TRUE(harness.backend().recipeMessageError());
  const std::string message = replayMessage(harness.backend());
  EXPECT_FALSE(message.empty());
  EXPECT_TRUE(message.find("超时") != std::string::npos ||
              message.find("timeout") != std::string::npos)
      << message;
  EXPECT_TRUE(harness.backend().logText().contains(QStringLiteral("Error: 配方回放失败")))
      << harness.backend().logText().toStdString();
  EXPECT_GE(elapsed, 1200) << "timeout should respect the configured wait budget";
  EXPECT_LT(elapsed, 8000);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot "), 0);
  EXPECT_GE(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 1U);
}

// ---------------------------------------------------------------------------
// Requirement 4: device snapshot mode isolation.
// ---------------------------------------------------------------------------

TEST(DevicePolling, PausesHiddenWindowAndUsesAdaptiveInterval) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  EXPECT_EQ(harness.backend().devicePollIntervalMs(), 1000);
  harness.backend().setWindowActivity(false, true);
  EXPECT_EQ(harness.backend().devicePollIntervalMs(), 4000);
  harness.backend().setWindowActivity(false, false);
  EXPECT_EQ(harness.backend().devicePollIntervalMs(), 0);
  EXPECT_TRUE(harness.backend().devicePollPaused());

  const std::size_t before = harness.countExactCalls("adb devices -l");
  spin(1400);
  EXPECT_EQ(harness.countExactCalls("adb devices -l"), before)
      << "a hidden/minimized window must not poll devices";

  harness.backend().setWindowActivity(true, true);
  EXPECT_EQ(harness.backend().devicePollIntervalMs(), 1000);
  EXPECT_TRUE(spinUntil(
      [&harness, before] {
        return harness.countExactCalls("adb devices -l") > before;
      },
      4000));
}

TEST(DevicePolling, ReusesFastbootProductCacheAndDetailsForUnchangedList) {
  BackendHarness harness("fastboot");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.model == "TestPhone" &&
           snapshot.codename == "testcodename";
  }));

  const std::size_t products =
      harness.countCalls("fastboot -s TESTSERIAL getvar product");
  const std::size_t details =
      harness.countCalls("fastboot -s TESTSERIAL getvar all");
  ASSERT_EQ(products, 1U);
  ASSERT_GE(details, 1U);

  const std::size_t polls_before = harness.countExactCalls("fastboot devices -l");
  ASSERT_TRUE(spinUntil(
      [&harness, polls_before] {
        return harness.countExactCalls("fastboot devices -l") >= polls_before + 2;
      },
      6000));
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL getvar product"), products)
      << "getvar product must be cached by serial + mode";
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL getvar all"), details)
      << "an unchanged device list must not re-read the selected device details";
}

TEST(DeviceSnapshot, ModeSwitchInvalidatesAdbDetailsButKeepsIdentity) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial &&
           snapshot.model == "TestPhone" && snapshot.codename == "testcodename" &&
           snapshot.android_version == "14" && snapshot.build == "TEST.1.2.3" &&
           snapshot.ab_slot == "a";
  }));

  const QVariantList adb_left = harness.backend().leftDetails();
  const QVariantList adb_right = harness.backend().rightDetails();
  EXPECT_EQ(detailValue(adb_left, "安卓版本"), "14");
  EXPECT_EQ(detailValue(adb_left, "品牌"), "TestBrand");
  EXPECT_EQ(detailValue(adb_right, "系统构建"), "TEST.1.2.3");
  EXPECT_EQ(detailValue(adb_right, "当前槽位"), "a");
  EXPECT_EQ(detailValue(adb_right, "型号"), "TestPhone");
  EXPECT_EQ(detailValue(adb_right, "设备代号"), "testcodename");
  EXPECT_EQ(detailValue(adb_right, "序列号"), kSerial);
  EXPECT_FALSE(harness.backend().devicePending());

  // The same serial moves from ADB to fastboot. getvar is delayed so the
  // pending ("读取中") state is observable before fastboot details arrive.
  harness.setState("getvar_delay_ms", "1500");
  harness.setFastbootMode(kSerial, "fastboot");
  harness.backend().refreshDevices();
  ASSERT_TRUE(spinUntil(
      [&harness] {
        return harness.backend().selectedIsFastboot() &&
               harness.backend().selectedSerial().toStdString() == kSerial &&
               harness.backend().devicePending();
      },
      10000));

  // Immediately after the mode switch: old ADB build/android/slot are gone,
  // other fields show 读取中, and only serial + confirmed identity survive.
  const QVariantList pending_left = harness.backend().leftDetails();
  const QVariantList pending_right = harness.backend().rightDetails();
  EXPECT_EQ(detailValue(pending_left, "安卓版本"), "读取中");
  EXPECT_EQ(detailTone(pending_left, "安卓版本"), "muted");
  EXPECT_EQ(detailValue(pending_left, "品牌"), "读取中");
  EXPECT_EQ(detailValue(pending_left, "A/B 分区"), "读取中");
  EXPECT_EQ(detailValue(pending_right, "当前槽位"), "读取中");
  EXPECT_EQ(detailValue(pending_right, "系统构建"), "读取中");
  EXPECT_EQ(detailValue(pending_right, "型号"), "TestPhone");
  EXPECT_EQ(detailValue(pending_right, "设备代号"), "testcodename");
  EXPECT_EQ(detailValue(pending_right, "序列号"), kSerial);
  EXPECT_NE(detailValue(pending_right, "系统构建"), "TEST.1.2.3");
  EXPECT_NE(detailValue(pending_left, "安卓版本"), "14");

  const ft::ai::DeviceSnapshot pending = harness.backend().currentDeviceSnapshot();
  EXPECT_TRUE(pending.connected);
  EXPECT_EQ(pending.serial, kSerial);
  EXPECT_EQ(pending.mode, "fastboot");
  EXPECT_EQ(pending.model, "TestPhone");
  EXPECT_EQ(pending.codename, "testcodename");
  EXPECT_TRUE(pending.android_version.empty());
  EXPECT_TRUE(pending.build.empty());
  EXPECT_TRUE(pending.ab_slot.empty());

  // Once the delayed fastboot getvar returns, the fastboot fields populate and
  // the ADB-only fields remain cleared.
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.build == "TEST.2.0" &&
           snapshot.android_version == "15" && snapshot.ab_slot == "b";
  }));
  ASSERT_TRUE(spinUntil(
      [&harness] { return !harness.backend().devicePending() && !harness.backend().busy(); },
      5000));
  const QVariantList fastboot_left = harness.backend().leftDetails();
  const QVariantList fastboot_right = harness.backend().rightDetails();
  EXPECT_EQ(detailValue(fastboot_right, "系统构建"), "TEST.2.0");
  EXPECT_EQ(detailValue(fastboot_right, "当前槽位"), "b");
  EXPECT_EQ(detailValue(fastboot_left, "安卓版本"), "15");
  EXPECT_EQ(detailValue(fastboot_right, "型号"), "TestPhone");
  EXPECT_EQ(detailValue(fastboot_right, "设备代号"), "testcodename");
  EXPECT_EQ(detailValue(fastboot_right, "序列号"), kSerial);
  EXPECT_NE(detailValue(fastboot_right, "系统构建"), "TEST.1.2.3");

  const ft::ai::DeviceSnapshot fastboot = harness.backend().currentDeviceSnapshot();
  EXPECT_EQ(fastboot.mode, "fastboot");
  EXPECT_EQ(fastboot.build, "TEST.2.0");
  EXPECT_EQ(fastboot.android_version, "15");
  EXPECT_EQ(fastboot.ab_slot, "b");
  EXPECT_NE(fastboot.build, "TEST.1.2.3");
}

TEST(DeviceSnapshot, FailedGetvarDoesNotLeakAdbFieldsIntoFastboot) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.build == "TEST.1.2.3";
  }));

  // The mode switch happens while fastboot getvar fails, so the new mode's
  // details can never be collected. The previous ADB snapshot must still be
  // gone rather than leaking into fastboot.
  harness.setState("getvar_fail", "1");
  harness.setFastbootMode(kSerial, "fastboot");
  harness.backend().refreshDevices();
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.serial == kSerial;
  }));
  ASSERT_TRUE(spinUntil(
      [&harness] {
        return !harness.backend().busy() && !harness.backend().devicePending();
      },
      8000));

  const ft::ai::DeviceSnapshot snapshot = harness.backend().currentDeviceSnapshot();
  EXPECT_EQ(snapshot.mode, "fastboot");
  EXPECT_EQ(snapshot.serial, kSerial);
  EXPECT_TRUE(snapshot.android_version.empty());
  EXPECT_TRUE(snapshot.build.empty());
  EXPECT_TRUE(snapshot.ab_slot.empty());
  EXPECT_NE(snapshot.build, "TEST.1.2.3");

  const QVariantList left = harness.backend().leftDetails();
  const QVariantList right = harness.backend().rightDetails();
  EXPECT_NE(detailValue(right, "系统构建"), "TEST.1.2.3");
  EXPECT_NE(detailValue(left, "安卓版本"), "14");
}

// ---------------------------------------------------------------------------
// Requirement 2: AI actions wait for the target mode via wait_for_mode.
// ---------------------------------------------------------------------------

TEST(AiActions, RebootWaitsForTargetModeBeforeReturning) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial &&
           snapshot.build == "TEST.1.2.3";
  }));

  harness.setState("adb_fastboot_delay_ms", "1200");
  AiActionCall call;
  const auto started_at = std::chrono::steady_clock::now();
  call.start(harness.backend(), QStringLiteral("liuguang_reboot"),
             QJsonObject{{QStringLiteral("target"), QStringLiteral("bootloader")}},
             aiActionContext(harness));
  ASSERT_TRUE(spinUntil(
      [&harness] {
        const auto* notifications = harness.backend().notifications();
        return notifications->state() == QStringLiteral("running") &&
               notifications->title() == QStringLiteral("等待设备进入 Fastboot…");
      },
      5000))
      << "the capsule must show the target mode while waiting";
  EXPECT_FALSE(call.finished);
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 10000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started_at)
                           .count();

  EXPECT_TRUE(call.ok) << call.error.toStdString();
  EXPECT_TRUE(call.error.isEmpty());
  EXPECT_GE(elapsed, 900);
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 1);
  EXPECT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "fastboot" && snapshot.serial == kSerial;
  }));
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(AiActions, RebootToSystemWaitsForAdbMode) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  harness.setState("adb_return_delay_ms", "1200");
  AiActionCall call;
  const auto started_at = std::chrono::steady_clock::now();
  call.start(harness.backend(), QStringLiteral("liuguang_reboot"),
             QJsonObject{{QStringLiteral("target"), QStringLiteral("system")}},
             aiActionContext(harness));
  ASSERT_TRUE(spinUntil(
      [&harness] {
        const auto* notifications = harness.backend().notifications();
        return notifications->state() == QStringLiteral("running") &&
               notifications->title() == QStringLiteral("等待设备进入 ADB…");
      },
      5000));
  EXPECT_FALSE(call.finished);
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 10000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started_at)
                           .count();

  EXPECT_TRUE(call.ok) << call.error.toStdString();
  EXPECT_GE(elapsed, 900);
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot"), 1);
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(AiActions, FlashWaitsForFastbootBeforePreflight) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  harness.setState("adb_fastboot_delay_ms", "800");
  const std::string image = harness.createImage("ai-wait-boot.img", "ai-wait-boot");
  AiActionCall call;
  call.start(
      harness.backend(), QStringLiteral("liuguang_flash"),
      QJsonObject{{QStringLiteral("partition"), QStringLiteral("boot")},
                  {QStringLiteral("image"), QString::fromStdString(image)}},
      aiActionContext(harness));
  ASSERT_TRUE(spinUntil(
      [&harness] {
        const auto* notifications = harness.backend().notifications();
        return notifications->state() == QStringLiteral("running") &&
               notifications->title() == QStringLiteral("等待设备进入 Fastboot…");
      },
      5000));
  EXPECT_FALSE(call.finished);
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 10000));

  EXPECT_TRUE(call.ok) << call.error.toStdString();
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 1);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash boot " + image), 1);
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(AiActions, EraseAndBackupWaitForFastbootBeforePreflight) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  AiActionCall erase;
  erase.start(harness.backend(), QStringLiteral("liuguang_erase"),
              QJsonObject{{QStringLiteral("partition"), QStringLiteral("cache")}},
              aiActionContext(harness));
  ASSERT_TRUE(spinUntil([&erase] { return erase.finished; }, 10000));
  EXPECT_TRUE(erase.ok) << erase.error.toStdString();
  EXPECT_EQ(harness.countExactCalls("fastboot -s TESTSERIAL erase cache"), 1);

  harness.setAdbMode(kSerial);
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));
  AiActionCall backup;
  backup.start(harness.backend(), QStringLiteral("liuguang_backup"),
               QJsonObject{{QStringLiteral("partition"), QStringLiteral("boot")}},
               aiActionContext(harness));
  ASSERT_TRUE(spinUntil([&backup] { return backup.finished; }, 10000));
  EXPECT_TRUE(backup.ok) << backup.error.toStdString();
  EXPECT_EQ(harness.countExactCalls("adb -s TESTSERIAL reboot bootloader"), 2);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL fetch boot "), 1);
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("success"));
  EXPECT_TRUE(harness.errors().isEmpty());
}

TEST(AiActions, ModeWaitTimeoutNamesSerialAndTargetMode) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "1500");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  // The device disappears after `adb reboot bootloader` and never reappears.
  harness.setState("adb_reboot_behavior", "none");
  AiActionCall call;
  const auto started_at = std::chrono::steady_clock::now();
  call.start(harness.backend(), QStringLiteral("liuguang_reboot"),
             QJsonObject{{QStringLiteral("target"), QStringLiteral("bootloader")}},
             aiActionContext(harness));
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 10000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started_at)
                           .count();

  EXPECT_FALSE(call.ok);
  const std::string error = call.error.toStdString();
  EXPECT_NE(error.find(kSerial), std::string::npos) << error;
  EXPECT_NE(error.find("fastboot"), std::string::npos) << error;
  EXPECT_TRUE(error.find("超时") != std::string::npos ||
              error.find("timeout") != std::string::npos)
      << error;
  EXPECT_GE(elapsed, 1200) << "timeout must respect LIUGUANG_AI_WAIT_TIMEOUT_MS";
  EXPECT_LT(elapsed, 6000);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL"), 0);
  EXPECT_EQ(harness.backend().notifications()->state(), QStringLiteral("error"));
}

TEST(AiActions, ModeWaitSerialChangeFailsFastWithoutWriting) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  harness.setState("adb_reboot_behavior", "other");
  const std::string image = harness.createImage("ai-serial.img", "ai-serial");
  AiActionCall call;
  const auto started_at = std::chrono::steady_clock::now();
  call.start(
      harness.backend(), QStringLiteral("liuguang_flash"),
      QJsonObject{{QStringLiteral("partition"), QStringLiteral("boot")},
                  {QStringLiteral("image"), QString::fromStdString(image)}},
      aiActionContext(harness));
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 10000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started_at)
                           .count();

  EXPECT_FALSE(call.ok);
  const std::string error = call.error.toStdString();
  EXPECT_NE(error.find(kSerial), std::string::npos) << error;
  EXPECT_NE(error.find(kOtherSerial), std::string::npos) << error;
  EXPECT_NE(error.find("fastboot"), std::string::npos) << error;
  EXPECT_LT(elapsed, 4000) << "a serial change must fail before the wait timeout";
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash"), 0);
}

TEST(AiActions, ModeWaitCanBeCancelledFromTheCapsule) {
  ScopedEnv timeout("LIUGUANG_AI_WAIT_TIMEOUT_MS", "8000");
  ScopedEnv poll("LIUGUANG_AI_WAIT_POLL_MS", "100");
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ASSERT_TRUE(harness.waitSnapshot([](const ft::ai::DeviceSnapshot& snapshot) {
    return snapshot.mode == "adb" && snapshot.serial == kSerial;
  }));

  harness.setState("adb_fastboot_delay_ms", "4000");
  const std::string image = harness.createImage("ai-cancel.img", "ai-cancel");
  AiActionCall call;
  call.start(
      harness.backend(), QStringLiteral("liuguang_flash"),
      QJsonObject{{QStringLiteral("partition"), QStringLiteral("boot")},
                  {QStringLiteral("image"), QString::fromStdString(image)}},
      aiActionContext(harness));
  ASSERT_TRUE(spinUntil(
      [&harness] {
        const auto* notifications = harness.backend().notifications();
        return notifications->state() == QStringLiteral("running") &&
               notifications->title() == QStringLiteral("等待设备进入 Fastboot…") &&
               notifications->cancellable();
      },
      5000));
  const auto cancel_at = std::chrono::steady_clock::now();
  harness.backend().notifications()->requestCancel();
  ASSERT_TRUE(spinUntil([&call] { return call.finished; }, 5000));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - cancel_at)
                           .count();

  EXPECT_FALSE(call.ok);
  const std::string error = call.error.toStdString();
  EXPECT_TRUE(error.find("取消") != std::string::npos ||
              error.find("cancel") != std::string::npos)
      << error;
  EXPECT_LT(elapsed, 3000);
  EXPECT_EQ(harness.countCalls("fastboot -s TESTSERIAL flash"), 0);
  EXPECT_FALSE(harness.backend().notifications()->cancellable());
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("LiuguangTests"));
  QCoreApplication::setApplicationName(QStringLiteral("gui-backend-test"));
  QSettings::setDefaultFormat(QSettings::IniFormat);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

TEST(Plugins, ControllerListsAndTogglesProfilePlugins) {
  BackendHarness harness("adb");
  harness.start();
  ASSERT_TRUE(harness.waitInitialLoad());
  ft::gui::AiController* ai = harness.backend().ai();
  ASSERT_NE(ai, nullptr);

  ai->refreshPlugins();
  const QVariantList plugins = ai->dshPlugins();
  auto find = [&plugins](const QString& name) -> QVariantMap {
    for (const QVariant& entry : plugins) {
      const QVariantMap map = entry.toMap();
      if (map.value(QStringLiteral("name")).toString() == name) {
        return map;
      }
    }
    return {};
  };
  const QVariantMap tools = find(QStringLiteral("liuguang-dsh-tools"));
  ASSERT_FALSE(tools.isEmpty());
  EXPECT_TRUE(tools.value(QStringLiteral("required")).toBool());
  EXPECT_TRUE(tools.value(QStringLiteral("enabled")).toBool());
  const QVariantMap prompt = find(QStringLiteral("liuguang-dsh-assistant-prompt"));
  ASSERT_FALSE(prompt.isEmpty());
  EXPECT_TRUE(prompt.value(QStringLiteral("enabled")).toBool());
  EXPECT_TRUE(prompt.value(QStringLiteral("locked")).toBool());

  ai->setApiSource(QStringLiteral("byok"));
  ASSERT_EQ(ai->apiSource(), QStringLiteral("byok"));
  ai->setPluginEnabled(QStringLiteral("liuguang-dsh-assistant-prompt"), false);
  EXPECT_FALSE(ai->pluginMessageError()) << ai->pluginMessage().toStdString();
  QVariantList after = ai->dshPlugins();
  bool prompt_enabled = true;
  for (const QVariant& entry : after) {
    const QVariantMap map = entry.toMap();
    if (map.value(QStringLiteral("name")).toString() ==
        QStringLiteral("liuguang-dsh-assistant-prompt")) {
      prompt_enabled = map.value(QStringLiteral("enabled")).toBool();
    }
  }
  EXPECT_FALSE(prompt_enabled);

  ai->setPluginEnabled(QStringLiteral("liuguang-dsh-assistant-prompt"), true);
  EXPECT_FALSE(ai->pluginMessageError()) << ai->pluginMessage().toStdString();
  after = ai->dshPlugins();
  prompt_enabled = false;
  for (const QVariant& entry : after) {
    const QVariantMap map = entry.toMap();
    if (map.value(QStringLiteral("name")).toString() ==
        QStringLiteral("liuguang-dsh-assistant-prompt")) {
      prompt_enabled = map.value(QStringLiteral("enabled")).toBool();
    }
  }
  EXPECT_TRUE(prompt_enabled);

  ai->setPluginEnabled(QStringLiteral("liuguang-dsh-tools"), false);
  EXPECT_TRUE(ai->pluginMessageError());
  EXPECT_FALSE(ai->pluginMessage().isEmpty());
}
