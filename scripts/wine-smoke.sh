#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_WINDOWS_BUILD_DIR:-${root}/build/windows-mingw}"

if [[ ! -f "${build_dir}/ft.exe" ]]; then
  echo "windows smoke: ${build_dir}/ft.exe not found" >&2
  echo "windows smoke: run 'cmake --preset windows-mingw && cmake --build --preset windows-mingw' first" >&2
  exit 1
fi

wine_bin="${WINE:-}"
if [[ -z "${wine_bin}" ]]; then
  for candidate in wine wine64; do
    if command -v "${candidate}" >/dev/null 2>&1; then
      wine_bin="$(command -v "${candidate}")"
      break
    fi
  done
fi
if [[ -z "${wine_bin}" ]]; then
  echo "windows smoke: wine/wine64 not found; install wine64" >&2
  exit 1
fi

export WINEPREFIX="${WINEPREFIX:-${build_dir}/wineprefix}"
export WINEDEBUG="${WINEDEBUG:--all}"

cd "${build_dir}"
echo "==> wine $("${wine_bin}" --version 2>/dev/null | head -n 1)"

version_json="$("${wine_bin}" ./ft.exe version --json)"
if ! grep -Eq '"version": "[^"]+"' <<<"${version_json}"; then
  echo "windows smoke: unexpected version --json output" >&2
  printf '%s\n' "${version_json}" >&2
  exit 1
fi

dry_run_json="$("${wine_bin}" ./ft.exe devices --dry-run --json \
  --adb-path 'C:\nonexistent\ft-adb' \
  --fastboot-path 'C:\nonexistent\ft-fastboot')"
if ! grep -q '"commands"' <<<"${dry_run_json}" || ! grep -q 'ft-adb' <<<"${dry_run_json}"; then
  echo "windows smoke: unexpected devices --dry-run output" >&2
  printf '%s\n' "${dry_run_json}" >&2
  exit 1
fi

devices_json="$("${wine_bin}" ./ft.exe devices --json \
  --adb-path 'tests\windows\ft_fake_adb.exe' \
  --fastboot-path 'tests\windows\ft_fake_fastboot.exe')"
if ! grep -q '"serial": "FTADB1"' <<<"${devices_json}" ||
   ! grep -q '"serial": "FTFB1"' <<<"${devices_json}"; then
  echo "windows smoke: fake adb/fastboot devices were not reported" >&2
  printf '%s\n' "${devices_json}" >&2
  exit 1
fi

getvar_json="$("${wine_bin}" ./ft.exe getvar current-slot --serial FTFB1 --json \
  --adb-path 'tests\windows\ft_fake_adb.exe' \
  --fastboot-path 'tests\windows\ft_fake_fastboot.exe')"
if ! grep -q '"key": "current-slot"' <<<"${getvar_json}" ||
   ! grep -q '"value": "a"' <<<"${getvar_json}"; then
  echo "windows smoke: fake fastboot getvar merge was not parsed" >&2
  printf '%s\n' "${getvar_json}" >&2
  exit 1
fi

if [[ -f "${root}/tools/platform-tools/windows/adb.exe" &&
      -f "${root}/tools/platform-tools/windows/fastboot.exe" ]]; then
  project_lookup_json="$("${wine_bin}" ./ft.exe devices --dry-run --json)"
  if ! grep -q 'platform-tools' <<<"${project_lookup_json}" ||
     ! grep -q 'adb.exe' <<<"${project_lookup_json}"; then
    echo "windows smoke: project-local platform-tools were not selected" >&2
    printf '%s\n' "${project_lookup_json}" >&2
    exit 1
  fi
  echo "==> project-local platform-tools lookup"
fi

echo "==> ft.exe version/dry-run/devices/getvar"
"${wine_bin}" ./tests/windows/ft_windows_smoke.exe

echo "windows smoke: CLI and process-layer checks passed"
