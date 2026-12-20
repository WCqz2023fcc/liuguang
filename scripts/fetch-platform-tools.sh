#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dest="${FT_PLATFORM_TOOLS_DIR:-${root}/tools/platform-tools}"

if [[ $# -eq 0 ]]; then
  targets=(linux windows macos)
else
  targets=("$@")
fi

download_dir="$(mktemp -d)"
trap 'rm -rf -- "${download_dir}"' EXIT

fetch_one() {
  local target="$1"
  local zip_os
  case "${target}" in
    linux) zip_os="linux" ;;
    windows) zip_os="windows" ;;
    macos|darwin) zip_os="darwin" ;;
    *)
      echo "fetch-platform-tools: unsupported target '${target}' (use linux, windows, macos or all)" >&2
      exit 2
      ;;
  esac
  local subdir="${target}"
  if [[ "${subdir}" == "darwin" ]]; then
    subdir="macos"
  fi

  local url="https://dl.google.com/android/repository/platform-tools-latest-${zip_os}.zip"
  local zip_path="${download_dir}/platform-tools-latest-${zip_os}.zip"
  echo "==> downloading ${url}"
  curl -fL --retry 3 --retry-delay 2 -o "${zip_path}" "${url}"

  local extract_dir="${download_dir}/extract-${zip_os}"
  rm -rf -- "${extract_dir}"
  mkdir -p "${extract_dir}"
  unzip -q "${zip_path}" -d "${extract_dir}"

  mkdir -p "${dest}"
  local target_dir="${dest}/${subdir}"
  if [[ "${target_dir}" != "${dest}/"* ]]; then
    echo "fetch-platform-tools: refusing to replace '${target_dir}'" >&2
    exit 1
  fi
  rm -rf -- "${target_dir}"
  mv "${extract_dir}/platform-tools" "${target_dir}"

  local revision
  revision="$(sed -n 's/^Pkg.Revision=//p' "${target_dir}/source.properties" | head -n 1)"
  echo "==> ${target_dir} (platform-tools ${revision:-unknown})"
}

if [[ " ${targets[*]} " == *" all "* ]]; then
  targets=(linux windows macos)
else
  normalized=()
  for target in "${targets[@]}"; do
    if [[ "${target}" == "darwin" ]]; then
      normalized+=(macos)
    else
      normalized+=("${target}")
    fi
  done
  targets=("${normalized[@]}")
fi

for target in "${targets[@]}"; do
  fetch_one "${target}"
done

echo "platform-tools are in ${dest} (ignored by git)"
