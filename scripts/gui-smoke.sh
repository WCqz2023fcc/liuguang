#!/usr/bin/env bash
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
trap 'rm -f -- "${log_file}"' EXIT

export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
timeout 30 "${gui}" --smoke \
  --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${root}/tests/gui/fake_fastboot.sh" 2>"${log_file}"

if ! grep -q '^Devices: 2$' "${log_file}"; then
  echo "gui smoke: expected the fake adb/fastboot devices to be listed" >&2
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
if grep -q '^Error \[' "${log_file}"; then
  echo "gui smoke: an operation reported an error" >&2
  cat "${log_file}" >&2
  exit 1
fi

echo "gui smoke: Qt window constructed, listed 2 fake devices, ran getvar and wait"
