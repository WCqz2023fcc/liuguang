#!/usr/bin/env bash
# Headless QML smoke test:
#   - fake adb/fastboot devices are listed and a fastboot product codename is resolved
#   - getvar / wait / ADB metrics / device details run through the GUI backend
#   - direct quick reboots (system -> FastbootD) execute without any confirmation
#     dialog; the task capsule and navigation keep working while busy
#   - the demo shell renders a 1280x800 screenshot without QML runtime errors
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"

if [[ ! -x "${gui}" ]]; then
  echo "gui smoke: ${gui} not found" >&2
  echo "gui smoke: run 'cmake --preset gui && cmake --build --preset gui' first" >&2
  exit 1
fi

log_file="$(mktemp)"
demo_screenshot="$(mktemp --suffix=.png)"
trap 'rm -f -- "${log_file}" "${demo_screenshot}"' EXIT

export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
export QT_QUICK_BACKEND="${QT_QUICK_BACKEND:-software}"
timeout 30 "${gui}" --smoke \
  --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${root}/tests/gui/fake_fastboot.sh" 2>"${log_file}"

if ! grep -q '^Devices: 2$' "${log_file}"; then
  echo "gui smoke: expected the fake adb/fastboot devices to be listed" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q '^Smoke device: GUIFB codename=guifb$' "${log_file}"; then
  echo "gui smoke: fastboot codename was not resolved through getvar product" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q 'Smoke: navigation while busy accepted' "${log_file}"; then
  echo "gui smoke: navigation was blocked while an operation was running" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q 'Smoke: capsule running' "${log_file}"; then
  echo "gui smoke: the task capsule never entered the running state" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q 'Smoke: capsule success' "${log_file}"; then
  echo "gui smoke: the task capsule never reported success" >&2
  cat "${log_file}" >&2
  exit 1
fi
if grep -q 'Smoke: capsule error' "${log_file}"; then
  echo "gui smoke: the task capsule reported an unexpected failure" >&2
  cat "${log_file}" >&2
  exit 1
fi
if grep -q 'Smoke: auto-confirming' "${log_file}"; then
  echo "gui smoke: quick reboots still went through a confirmation step" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q '^getvar all on GUIFB:$' "${log_file}"; then
  echo "gui smoke: getvar was not executed through the GUI" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q "Device 'GUIFB' reached 'fastboot'" "${log_file}"; then
  echo "gui smoke: wait did not reach the fake fastboot device" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q '^Metrics on GUISERIAL: storage=50% memory=36% battery=76% cpu=8$' "${log_file}"; then
  echo "gui smoke: live ADB device metrics were not collected" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q '^Info on GUISERIAL: brand=Redmi model=GuiSmoke android=13 slot=b selinux=Enforcing$' "${log_file}"; then
  echo "gui smoke: live ADB device details were not collected" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q "Reboot completed: device 'GUISERIAL' to 'system'." "${log_file}"; then
  echo "gui smoke: quick reboot to system did not reach the fake adb tool" >&2
  cat "${log_file}" >&2
  exit 1
fi
if ! grep -q "Reboot completed: device 'GUIFB' to 'fastbootd'." "${log_file}"; then
  echo "gui smoke: quick reboot to FastbootD did not reach the fake fastboot tool" >&2
  cat "${log_file}" >&2
  exit 1
fi
if grep -q '^Error \[' "${log_file}"; then
  echo "gui smoke: an operation reported an error" >&2
  cat "${log_file}" >&2
  exit 1
fi
if grep -Eq 'ReferenceError|TypeError|QQmlApplicationEngine failed|Binding loop|is not defined' \
    "${log_file}"; then
  echo "gui smoke: QML reported a runtime error" >&2
  cat "${log_file}" >&2
  exit 1
fi

if ! timeout 30 "${gui}" --demo --screenshot "${demo_screenshot}" --size 1280x800 \
    2>"${log_file}"; then
  echo "gui smoke: the demo shell exited with an error" >&2
  cat "${log_file}" >&2
  exit 1
fi
if [[ ! -s "${demo_screenshot}" ]]; then
  echo "gui smoke: the demo shell screenshot was not created" >&2
  cat "${log_file}" >&2
  exit 1
fi
if grep -Eq 'ReferenceError|TypeError|QQmlApplicationEngine failed|Binding loop|is not defined' \
    "${log_file}"; then
  echo "gui smoke: the QML shell reported a runtime error" >&2
  cat "${log_file}" >&2
  exit 1
fi

echo "gui smoke: Qt Quick window constructed, listed 2 fake devices, ran getvar, wait, metrics and device details"
echo "gui smoke: direct quick reboots ran without confirmation; fastboot codename, navigation and capsule transitions were exercised"
echo "gui smoke: demo shell rendered a 1280x800 screenshot"
