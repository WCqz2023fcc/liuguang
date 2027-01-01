#!/usr/bin/env bash
# Build the self-contained Node + DSH runtime bundled into release packages.
#
# Usage:
#   scripts/build-ai-runtime.sh <linux|windows> [--output DIR]
#
# The runtime contains an official Node.js binary for the target and the
# @deepseek-ai/dsh package with production dependencies installed for that
# target. It never copies Liuguang settings, API keys or device tokens.
#
# Versions can be pinned with FT_AI_NODE_VERSION and FT_AI_DSH_VERSION.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
  sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

target="${1:-}"
if [[ -z "${target}" ]]; then
  usage >&2
  exit 2
fi
shift

output="${FT_AI_RUNTIME_OUTPUT:-${root}/build/ai-runtime/${target}}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --output)
      output="${2:?--output needs a directory}"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "build-ai-runtime: unknown argument: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

case "${target}" in
  linux|windows)
    ;;
  *)
    echo "build-ai-runtime: target must be linux or windows: ${target}" >&2
    exit 2
    ;;
esac

node_version="${FT_AI_NODE_VERSION:-24.24.0}"
dsh_version="${FT_AI_DSH_VERSION:-0.3.0-rc.4}"
cache="${root}/build/ai-runtime-cache"
mkdir -p "${cache}"

fetch_file() {
  local url="$1"
  local destination="$2"
  if [[ ! -f "${destination}" ]]; then
    echo "build-ai-runtime: downloading ${url}"
    curl -fsSL --retry 3 --retry-delay 2 -o "${destination}.partial" "${url}"
    mv -- "${destination}.partial" "${destination}"
  fi
}

verify_sha256() {
  local file="$1"
  local expected="$2"
  if [[ -z "${expected}" ]]; then
    echo "build-ai-runtime: no SHA-256 entry for ${file}" >&2
    exit 1
  fi
  local actual
  actual="$(sha256sum "${file}" | awk '{print $1}')"
  if [[ "${actual}" != "${expected}" ]]; then
    echo "build-ai-runtime: SHA-256 mismatch for ${file}" >&2
    echo "build-ai-runtime: expected ${expected}" >&2
    echo "build-ai-runtime: actual   ${actual}" >&2
    exit 1
  fi
}

# Always fetch the Linux distribution: it supplies npm for dependency
# installation and the target Node binary for Linux packages.
linux_archive="${cache}/node-v${node_version}-linux-x64.tar.xz"
linux_node_dir="${cache}/node-v${node_version}-linux-x64"
sums_file="${cache}/SHASUMS256-v${node_version}.txt"
fetch_file "https://nodejs.org/dist/v${node_version}/SHASUMS256.txt" "${sums_file}"
linux_sum="$(awk -v name="node-v${node_version}-linux-x64.tar.xz" '$2 == name { print $1 }' "${sums_file}")"
fetch_file "https://nodejs.org/dist/v${node_version}/node-v${node_version}-linux-x64.tar.xz" \
  "${linux_archive}"
verify_sha256 "${linux_archive}" "${linux_sum}"
if [[ ! -x "${linux_node_dir}/bin/node" ]]; then
  rm -rf -- "${linux_node_dir}"
  tar -xJf "${linux_archive}" -C "${cache}"
fi
if [[ ! -x "${linux_node_dir}/bin/node" ]]; then
  echo "build-ai-runtime: ${linux_node_dir}/bin/node is missing after extraction" >&2
  exit 1
fi

win_node_dir=""
if [[ "${target}" == "windows" ]]; then
  win_archive="${cache}/node-v${node_version}-win-x64.zip"
  win_node_dir="${cache}/node-v${node_version}-win-x64"
  win_sum="$(awk -v name="node-v${node_version}-win-x64.zip" '$2 == name { print $1 }' "${sums_file}")"
  fetch_file "https://nodejs.org/dist/v${node_version}/node-v${node_version}-win-x64.zip" \
    "${win_archive}"
  verify_sha256 "${win_archive}" "${win_sum}"
  if [[ ! -f "${win_node_dir}/node.exe" ]]; then
    rm -rf -- "${win_node_dir}"
    unzip -q "${win_archive}" -d "${cache}"
  fi
  if [[ ! -f "${win_node_dir}/node.exe" ]]; then
    echo "build-ai-runtime: ${win_node_dir}/node.exe is missing after extraction" >&2
    exit 1
  fi
fi

export PATH="${linux_node_dir}/bin:${PATH}"
npm_bin="${linux_node_dir}/bin/npm"

dsh_tarball="${cache}/deepseek-ai-dsh-${dsh_version}.tgz"
if [[ ! -f "${dsh_tarball}" ]]; then
  echo "build-ai-runtime: fetching @deepseek-ai/dsh@${dsh_version}"
  (
    cd "${cache}"
    "${npm_bin}" pack "@deepseek-ai/dsh@${dsh_version}" --silent
  )
fi
if [[ ! -f "${dsh_tarball}" ]]; then
  echo "build-ai-runtime: npm pack did not create ${dsh_tarball}" >&2
  exit 1
fi

case "${target}" in
  linux)
    npm_platform=(--os=linux --cpu=x64)
    ;;
  windows)
    npm_platform=(--os=win32 --cpu=x64)
    ;;
esac

stage="${cache}/dsh-${target}-${dsh_version}"
marker="${stage}/.liuguang-runtime-ok"
if [[ ! -f "${marker}" ]]; then
  echo "build-ai-runtime: installing DSH dependencies for ${target}"
  rm -rf -- "${stage}"
  mkdir -p "${stage}"
  tar -xzf "${dsh_tarball}" -C "${stage}" --strip-components=1
  (
    cd "${stage}"
    "${npm_bin}" install \
      --omit=dev \
      --ignore-scripts \
      --no-audit \
      --no-fund \
      --loglevel=error \
      "${npm_platform[@]}"
  )
  touch "${marker}"
fi
if [[ ! -f "${stage}/lib/bin.js" ]]; then
  echo "build-ai-runtime: DSH runtime entry point is missing from ${stage}" >&2
  exit 1
fi

case "${output}" in
  /|"${HOME}"|"${root}")
    echo "build-ai-runtime: refusing to replace ${output}" >&2
    exit 1
    ;;
esac
rm -rf -- "${output}"
mkdir -p "${output}/dsh"
cp -a "${stage}/." "${output}/dsh/"
rm -f -- "${output}/dsh/.liuguang-runtime-ok"

if [[ "${target}" == "linux" ]]; then
  install -m 0755 "${linux_node_dir}/bin/node" "${output}/node"
  install -m 0644 "${linux_node_dir}/LICENSE" "${output}/LICENSE-node.txt"
else
  install -m 0755 "${win_node_dir}/node.exe" "${output}/node.exe"
  install -m 0644 "${win_node_dir}/LICENSE" "${output}/LICENSE-node.txt"
fi
install -m 0644 "${stage}/LICENSE" "${output}/LICENSE-dsh.txt"
cat >"${output}/VERSION.txt" <<EOF
Node.js ${node_version}
@deepseek-ai/dsh ${dsh_version}
target ${target}
EOF

if [[ "${target}" == "linux" ]]; then
  tmp_home="$(mktemp -d)"
  trap 'rm -rf -- "${tmp_home}"' EXIT
  "${output}/node" --version >/dev/null
  DSH_HOME="${tmp_home}" "${output}/node" "${output}/dsh/lib/bin.js" --version >/dev/null
fi

echo "build-ai-runtime: created ${output}"
du -sh "${output}"
